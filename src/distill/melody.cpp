// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/melody.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "distill/key.hpp"
#include "distill/score.hpp"
#include "distill/voices.hpp"

namespace w2b::distill {

namespace {

constexpr std::uint64_t kMaxTotalSamples = 2147483647ULL;  // t の保証範囲（2^31 未満）

// 周波数 frequency を，S = shift のときの乗数（実数）にする．
double real_multiplier(double frequency, std::uint32_t rate, int shift) {
    return frequency * std::ldexp(1.0, shift + 8) / static_cast<double>(rate);
}

bool in_range(double multiplier) {
    const long rounded = std::lround(multiplier);
    return rounded >= kMelodyMinMultiplier && rounded <= kMelodyMaxMultiplier;
}

}  // namespace

MelodyLine arrange_melody(const Analysis& analysis) {
    const std::size_t steps = analysis.steps.size();
    MelodyLine line;
    line.rate = analysis.rate;
    line.tick = analysis.tick;
    line.multipliers.assign(steps, static_cast<std::uint8_t>(kMelodyRest));
    if (steps == 0 || !(analysis.reference > 0.0)) {
        return line;
    }
    const Voices voices = pick_voices(analysis, estimate_key(analysis));

    // S を選ぶ：オクターブを移さずに入るステップがいちばん多い値．同数なら大きいほう（乗数が大きく，音程が細かい）．
    std::size_t best_count = 0;
    for (int shift = 0; shift <= kMelodyMaxShift; ++shift) {
        std::size_t count = 0;
        for (const Candidate& note : voices.lead) {
            if (note.strength > 0.0 &&
                in_range(real_multiplier(equal_temperament_frequency(note.note), line.rate, shift))) {
                ++count;
            }
        }
        if (count >= best_count) {
            best_count = count;
            line.shift = shift;
        }
    }

    for (std::size_t s = 0; s < steps; ++s) {
        if (!(voices.lead[s].strength > 0.0)) {
            continue;
        }
        double multiplier = real_multiplier(equal_temperament_frequency(voices.lead[s].note), line.rate, line.shift);
        bool moved = false;
        // 範囲（36〜126）は 1 オクターブより広いので，オクターブ単位で動かせば必ず入る．
        while (std::lround(multiplier) < kMelodyMinMultiplier) {
            multiplier *= 2.0;
            moved = true;
        }
        while (std::lround(multiplier) > kMelodyMaxMultiplier) {
            multiplier /= 2.0;
            moved = true;
        }
        const long rounded = std::lround(multiplier);
        line.multipliers[s] = static_cast<std::uint8_t>(rounded);
        line.moved += moved ? 1 : 0;
        line.worst_cents =
            std::max(line.worst_cents, std::abs(1200.0 * std::log2(static_cast<double>(rounded) / multiplier)));
    }
    return line;
}

std::size_t step_count(const MelodyLine& line) {
    if (line.rate < kMinRate || line.rate > kMaxRate) {
        throw std::invalid_argument("distill: the sample rate must be between 4000 and 48000 Hz");
    }
    if (line.tick == 0) {
        throw std::invalid_argument("distill: the step length must be at least 1 sample");
    }
    if (line.shift < 0 || line.shift > kMelodyMaxShift) {
        throw std::invalid_argument("distill: the melody shift is out of range");
    }
    const std::size_t steps = line.multipliers.size();
    if (steps == 0) {
        throw std::invalid_argument("distill: the melody has no steps");
    }
    for (const std::uint8_t m : line.multipliers) {
        if (m < kMelodyRest || m > kMelodyMaxMultiplier) {
            throw std::invalid_argument("distill: a melody multiplier is out of range");
        }
    }
    if (static_cast<std::uint64_t>(steps) > kMaxTotalSamples / line.tick) {
        throw std::invalid_argument("distill: the song is too long (2^31 samples or more)");
    }
    return steps;
}

double melody_frequency(const MelodyLine& line, int multiplier) {
    return static_cast<double>(multiplier) * static_cast<double>(line.rate) / std::ldexp(1.0, line.shift + 8);
}

ir::Program build_melody_program(const MelodyLine& line, bool loop) {
    using namespace ir;
    const std::size_t steps = step_count(line);

    Program program;
    program.tables.emplace_back(line.multipliers.begin(), line.multipliers.end());

    const double tick = static_cast<double>(line.tick);
    const double total = tick * static_cast<double>(steps);
    const NodePtr time = t();
    // 表の上の位置．ループするなら全体の長さで折り返す（位相は折り返さない t から作る）．
    const NodePtr position = loop ? mod(time, constant(total)) : time;
    const NodePtr code = index(0, idiv(position, constant(tick)));
    // のこぎり波：(t % 2^(S+8)) * 乗数 >> S．先に t % 2^(S+8) を取るので 2^31 未満に収まり，JS でも C の int でも
    // 同じ値になる．下位 8 ビットは t を折り返しても変わらない（2^(S+8) × 乗数 >> S は 256 の倍数）．
    const NodePtr reduced = mod(time, constant(std::ldexp(1.0, line.shift + 8)));
    const NodePtr saw = shr(mul(reduced, code), constant(line.shift));
    const NodePtr voice = cond(lt(code, constant(kMelodyMinMultiplier)), constant(128), saw);
    // ループしないときは，範囲外を引かせない（JS は NaN，C は未定義動作になる）．
    program.root = loop ? voice : cond(lt(time, constant(total)), voice, constant(128));
    return program;
}

std::uint8_t melody_byte(const MelodyLine& line, std::uint64_t t, bool loop) {
    const std::uint64_t total = static_cast<std::uint64_t>(line.multipliers.size()) * line.tick;
    if (total == 0 || (!loop && t >= total)) {
        return 128;
    }
    const std::uint64_t position = loop ? t % total : t;
    const std::uint64_t code = line.multipliers[static_cast<std::size_t>(position / line.tick)];
    if (code < static_cast<std::uint64_t>(kMelodyMinMultiplier)) {
        return 128;
    }
    const std::uint64_t reduced = t % (std::uint64_t{1} << (line.shift + 8));
    return static_cast<std::uint8_t>((reduced * code) >> line.shift);
}

}  // namespace w2b::distill
