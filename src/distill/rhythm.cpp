// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/rhythm.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

#include "distill/key.hpp"
#include "distill/pattern_ir.hpp"
#include "distill/voices.hpp"

namespace w2b::distill {

namespace {

constexpr std::uint64_t kMaxTotalSamples = 2147483647ULL;  // t の保証範囲（2^31 未満）

// ir::Program::tables の並び．
constexpr std::size_t kTableTuning = 0;      // 12 音の位相増分
constexpr std::size_t kTableNoise = 1;       // ノイズの乱数
constexpr std::size_t kTableNoteDict = 2;    // ベースの音程の辞書
constexpr std::size_t kTableNoteOrder = 3;
constexpr std::size_t kTableLevelDict = 4;   // 音量の辞書（共通）
constexpr std::size_t kTableLevelOrder = 5;  // + トラック（0: ベース，1: キック，2: スネア，3: ハット）
constexpr std::size_t kTableCount = 9;
constexpr std::size_t kTracks = 4;

// キックの式 (C / (u + A) | 0) % 2 の定数（8000 Hz のとき）．位相の進みは C / (u + A)^2 [半周期 / サンプル] なので，
// 鳴り始めは C / (2 A^2) × rate = 180 Hz，300 サンプル後に 45 Hz まで下がる．ほかのレートでは時間が同じになるよう比例させる．
constexpr double kKickScaleAt8000 = 4050.0;
constexpr double kKickOffsetAt8000 = 300.0;

constexpr std::array<double, 3> kLevelSteps = {0.15, 0.4, 0.75};  // ベース：強さ → 音量 1 / 2 / 3
constexpr double kBassBoost = 2.0;       // ベースは 2 倍に見積もって音量を決める（主役にする）
constexpr std::array<double, 3> kKickSteps = {0.3, 0.5, 0.75};    // キック：大きい立ち上がりに対する割合 → 音量
constexpr double kSnareFrom = 0.5;       // 高域の雑音の立ち上がりがこれ以上ならスネア（0.75 以上で音量 3，未満は 2）
constexpr double kSnareLoud = 0.75;
constexpr double kHatFrom = 0.15;        // これ以上（スネア未満）ならハット（0.3 以上で音量 2，未満は 1）
constexpr double kHatLoud = 0.3;
constexpr double kOnsetFloor = 0.004;    // 立ち上がりの基準の下限（曲全体のエネルギーの基準に対する割合）

std::uint64_t kick_scale(std::uint32_t rate) {
    return static_cast<std::uint64_t>(std::llround(kKickScaleAt8000 * rate / 8000.0));
}

std::uint64_t kick_offset(std::uint32_t rate) {
    return static_cast<std::uint64_t>(std::max(1LL, std::llround(kKickOffsetAt8000 * rate / 8000.0)));
}

std::uint64_t hat_length(std::uint32_t tick) {
    return std::max<std::uint64_t>(1, tick / 4);
}

std::size_t count_differences(const RhythmScore& a, const RhythmScore& b) {
    std::size_t count = 0;
    for (std::size_t s = 0; s < a.bass.size(); ++s) {
        count += (a.bass[s] == b.bass[s]) ? 0 : 1;
        count += (a.kick[s] == b.kick[s]) ? 0 : 1;
        count += (a.snare[s] == b.snare[s]) ? 0 : 1;
        count += (a.hat[s] == b.hat[s]) ? 0 : 1;
    }
    return count;
}

}  // namespace

RhythmScore arrange_rhythm(const Analysis& analysis) {
    const std::size_t steps = analysis.steps.size();
    RhythmScore score;
    score.rate = analysis.rate;
    score.tick = analysis.tick;
    score.bass.assign(steps, Step{});
    score.kick.assign(steps, 0);
    score.snare.assign(steps, 0);
    score.hat.assign(steps, 0);
    if (steps == 0 || !(analysis.reference > 0.0)) {
        return score;
    }

    const Voices voices = pick_voices(analysis, estimate_key(analysis));
    for (std::size_t s = 0; s < steps; ++s) {
        const Candidate& bass = voices.bass[s];
        if (bass.strength > 0.0) {
            const std::uint8_t level = quantize_level(bass.strength * kBassBoost, kLevelSteps);
            score.bass[s] = Step{static_cast<std::uint8_t>(bass.note), std::max<std::uint8_t>(level, 1)};
        }
    }

    if (analysis.total_reference > 0.0) {
        const double floor = kOnsetFloor * analysis.total_reference;
        std::vector<double> low(steps);
        std::vector<double> noise(steps);
        for (std::size_t s = 0; s < steps; ++s) {
            low[s] = analysis.steps[s].low_energy;
            noise[s] = analysis.steps[s].noise_energy;
        }
        const std::vector<double> kick = onset_strengths(low, floor);
        const std::vector<double> hit = onset_strengths(noise, floor);
        for (std::size_t s = 0; s < steps; ++s) {
            score.kick[s] = quantize_level(kick[s], kKickSteps);
            if (hit[s] >= kSnareFrom) {
                score.snare[s] = (hit[s] >= kSnareLoud) ? 3 : 2;
            } else if (hit[s] >= kHatFrom) {
                score.hat[s] = (hit[s] >= kHatLoud) ? 2 : 1;
            }
        }
    }
    return score;
}

std::size_t step_count(const RhythmScore& score) {
    if (score.rate < kMinRate || score.rate > kMaxRate) {
        throw std::invalid_argument("distill: the sample rate must be between 4000 and 48000 Hz");
    }
    if (score.tick == 0) {
        throw std::invalid_argument("distill: the step length must be at least 1 sample");
    }
    const std::size_t steps = score.bass.size();
    if (steps == 0) {
        throw std::invalid_argument("distill: the song has no steps");
    }
    if (score.kick.size() != steps || score.snare.size() != steps || score.hat.size() != steps) {
        throw std::invalid_argument("distill: the tracks have different lengths");
    }
    for (std::size_t s = 0; s < steps; ++s) {
        const Step& bass = score.bass[s];
        if (bass.note >= kNoteCount || bass.level >= kLevelCount || score.kick[s] >= kLevelCount ||
            score.snare[s] >= kLevelCount || score.hat[s] >= kLevelCount) {
            throw std::invalid_argument("distill: a note or level is out of range");
        }
        if (bass.level == 0 && bass.note != 0) {
            throw std::invalid_argument("distill: a rest must have note 0");
        }
    }
    if (static_cast<std::uint64_t>(steps) > kMaxTotalSamples / score.tick) {
        throw std::invalid_argument("distill: the song is too long (2^31 samples or more)");
    }
    return steps;
}

RhythmBuilt build_rhythm_program(const RhythmScore& score, int tolerance, bool loop) {
    using namespace ir;

    const std::size_t steps = step_count(score);
    if (tolerance < 0 || tolerance > kPatternSteps) {
        throw std::invalid_argument("distill: tolerance must be between 0 and 8");
    }

    RhythmBuilt built;

    // ---- 辞書にまとめる ----
    const std::vector<std::vector<std::uint8_t>> note_track = {fill_rest_notes(score.bass)};
    built.notes = compress_patterns(note_track, tolerance);
    const std::vector<std::uint8_t> notes = expand_patterns(built.notes, steps).front();
    std::vector<std::vector<std::uint8_t>> level_tracks(kTracks, std::vector<std::uint8_t>(steps));
    for (std::size_t s = 0; s < steps; ++s) {
        level_tracks[0][s] = score.bass[s].level;
    }
    level_tracks[1] = score.kick;
    level_tracks[2] = score.snare;
    level_tracks[3] = score.hat;
    built.levels = compress_patterns(level_tracks, tolerance);
    const std::vector<std::vector<std::uint8_t>> levels = expand_patterns(built.levels, steps);

    // ---- まとめた後の（式が実際に鳴らす）楽譜 ----
    built.score.rate = score.rate;
    built.score.tick = score.tick;
    built.score.bass.resize(steps);
    for (std::size_t s = 0; s < steps; ++s) {
        built.score.bass[s] = (levels[0][s] == 0) ? Step{} : Step{notes[s], levels[0][s]};
    }
    built.score.kick = levels[1];
    built.score.snare = levels[2];
    built.score.hat = levels[3];
    built.changed = count_differences(built.score, score);

    // ---- テーブル ----
    const Tuning tuning = make_tuning(score.rate);
    Program& program = built.program;
    program.tables.resize(kTableCount);
    for (const std::uint8_t increment : tuning.increments) {
        program.tables[kTableTuning] += static_cast<char>(increment);
    }
    program.tables[kTableNoise] = noise_table();
    program.tables[kTableNoteDict] = built.notes.patterns;
    program.tables[kTableNoteOrder] = built.notes.orders.front();
    program.tables[kTableLevelDict] = built.levels.patterns;
    for (std::size_t c = 0; c < kTracks; ++c) {
        program.tables[kTableLevelOrder + c] = built.levels.orders[c];
    }

    // ---- 式 ----
    const ScorePosition at = score_position(score.tick, steps, loop, tuning.cycle_bits);
    const double tick = static_cast<double>(score.tick);
    const NodePtr in_step = mod(at.position, constant(tick));  // u：ステップの中の位置
    const auto level = [&](std::size_t track) {
        return pattern_lookup(at, kTableLevelDict, kTableLevelOrder + track, built.levels.id_chars);
    };
    // 長さ length サンプルで gain → 0 に直線で下がる包絡：((length - u) * gain / length | 0)．
    const auto decay = [&](double length, int gain) {
        return idiv(mul(sub(constant(length), in_step), constant(gain)), constant(length));
    };

    // ベース：矩形波．
    const NodePtr note = pattern_lookup(at, kTableNoteDict, kTableNoteOrder, built.notes.id_chars);
    const NodePtr bass_bit =
        mod(shr(note_phase(at, note, kTableTuning), constant(tuning.cycle_bits - 1)), constant(2));
    const NodePtr bass = mul(mul(bipolar(bass_bit), level(0)), constant(kRhythmBassGain));

    // キック：高さが下がっていく矩形波．
    const NodePtr kick_bit =
        mod(idiv(constant(static_cast<double>(kick_scale(score.rate))),
                 add(in_step, constant(static_cast<double>(kick_offset(score.rate))))),
            constant(2));
    const NodePtr kick = mul(mul(bipolar(kick_bit), level(1)), decay(tick, kRhythmKickGain));

    // スネアとハット：ノイズ．ハットはステップの最初の 1/4 だけ．
    const NodePtr noise = bipolar(noise_bit_node(at, kTableNoise));
    const NodePtr snare = mul(mul(noise, level(2)), decay(tick, kRhythmSnareGain));
    const double hat_samples = static_cast<double>(hat_length(score.tick));
    const NodePtr hat = cond(lt(in_step, constant(hat_samples)),
                             mul(mul(noise, level(3)), decay(hat_samples, kRhythmHatGain)), constant(0));

    const NodePtr mix = add(add(add(add(constant(128), bass), kick), snare), hat);
    // ループしないときは，範囲外を引かせない（JS は NaN，C は未定義動作になる）．
    const double total = tick * static_cast<double>(steps);
    program.root = loop ? mix : cond(lt(at.time, constant(total)), mix, constant(128));
    return built;
}

RhythmSynth::RhythmSynth(const RhythmScore& score) : score_(score) {
    const std::size_t steps = step_count(score);
    tuning_ = make_tuning(score.rate);
    total_ = static_cast<std::uint64_t>(steps) * score.tick;
    kick_scale_ = kick_scale(score.rate);
    kick_offset_ = kick_offset(score.rate);
    hat_length_ = hat_length(score.tick);
}

std::uint8_t RhythmSynth::byte(std::uint64_t t, bool loop) const {
    if (!loop && t >= total_) {
        return 128;
    }
    const std::uint64_t position = loop ? t % total_ : t;
    const std::size_t step = static_cast<std::size_t>(position / score_.tick);
    const std::int64_t tick = score_.tick;
    const std::int64_t u = static_cast<std::int64_t>(position % score_.tick);

    std::int64_t out = 128;
    const Step& bass = score_.bass[step];
    const std::uint64_t reduced = t % (std::uint64_t{1} << tuning_.cycle_bits);
    const std::uint64_t phase = (reduced * tuning_.increments[static_cast<std::size_t>(bass.note % 12)])
                                << (bass.note / 12);
    const std::int64_t bass_bit = static_cast<std::int64_t>((phase >> (tuning_.cycle_bits - 1)) % 2);
    out += (bass_bit * 2 - 1) * bass.level * kRhythmBassGain;

    const std::int64_t kick_bit =
        static_cast<std::int64_t>((kick_scale_ / (static_cast<std::uint64_t>(u) + kick_offset_)) % 2);
    out += (kick_bit * 2 - 1) * score_.kick[step] * ((tick - u) * kRhythmKickGain / tick);

    const std::int64_t noise = noise_bit(t) * 2 - 1;
    out += noise * score_.snare[step] * ((tick - u) * kRhythmSnareGain / tick);
    const std::int64_t hat = static_cast<std::int64_t>(hat_length_);
    if (u < hat) {
        out += noise * score_.hat[step] * ((hat - u) * kRhythmHatGain / hat);
    }
    return static_cast<std::uint8_t>(out);
}

}  // namespace w2b::distill
