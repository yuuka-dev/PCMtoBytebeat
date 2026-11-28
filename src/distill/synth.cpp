// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/synth.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace w2b::distill {

namespace {

constexpr std::size_t kBlock = static_cast<std::size_t>(kPatternSteps);
constexpr std::size_t kTracks = static_cast<std::size_t>(kPitchedChannels) + 1;  // 3 声 + ノイズ

// ir::Program::tables の並び．
constexpr std::size_t kTableTuning = 0;      // 12 音の位相増分
constexpr std::size_t kTableWave = 1;        // 三角波
constexpr std::size_t kTableNoise = 2;       // ノイズの乱数
constexpr std::size_t kTableNoteDict = 3;    // + チャンネル（0..2）
constexpr std::size_t kTableNoteOrder = 6;   // + チャンネル（0..2）
constexpr std::size_t kTableLevelDict = 9;   // 音量の辞書（共通）
constexpr std::size_t kTableLevelOrder = 10; // + チャンネル（0..3．3 はノイズ）
constexpr std::size_t kTableCount = 14;

// 休符を「同じブロックの中の音」で埋めた音程の列．
//   先頭の休符はブロックで最初に鳴る音，それ以降の休符は直前に鳴った音．全部が休符のブロックは 0．
// 休符の音程は鳴らないので何でもよい．前のブロックに左右されない決め方にしておくと，
// 休符の位置だけが違うブロックが同じパターンにまとまる．
std::vector<std::uint8_t> filled_notes(const std::vector<Step>& track) {
    std::vector<std::uint8_t> out(track.size(), 0);
    for (std::size_t begin = 0; begin < track.size(); begin += kBlock) {
        const std::size_t end = std::min(begin + kBlock, track.size());
        std::size_t first = begin;
        while (first < end && track[first].level == 0) {
            ++first;
        }
        if (first == end) {
            continue;
        }
        std::uint8_t current = track[first].note;
        for (std::size_t i = begin; i < end; ++i) {
            if (track[i].level != 0) {
                current = track[i].note;
            }
            out[i] = current;
        }
    }
    return out;
}

std::size_t count_differences(const Song& a, const Song& b) {
    std::size_t count = 0;
    for (std::size_t c = 0; c < a.pitched.size(); ++c) {
        for (std::size_t s = 0; s < a.pitched[c].size(); ++s) {
            count += (a.pitched[c][s] == b.pitched[c][s]) ? 0 : 1;
        }
    }
    for (std::size_t s = 0; s < a.noise.size(); ++s) {
        count += (a.noise[s] == b.noise[s]) ? 0 : 1;
    }
    return count;
}

}  // namespace

Distilled build_synth_program(const Song& song, int tolerance, bool loop) {
    using namespace ir;

    const std::size_t steps = step_count(song);
    if (tolerance < 0 || tolerance > kPatternSteps) {
        throw std::invalid_argument("distill: tolerance must be between 0 and 8");
    }

    Distilled d;

    // ---- 辞書にまとめる ----
    std::vector<std::vector<std::uint8_t>> level_tracks(kTracks, std::vector<std::uint8_t>(steps));
    std::vector<std::vector<std::uint8_t>> notes(song.pitched.size());
    for (std::size_t c = 0; c < song.pitched.size(); ++c) {
        const std::vector<std::vector<std::uint8_t>> one = {filled_notes(song.pitched[c])};
        d.notes[c] = compress_patterns(one, tolerance);
        notes[c] = expand_patterns(d.notes[c], steps).front();
        for (std::size_t s = 0; s < steps; ++s) {
            level_tracks[c][s] = song.pitched[c][s].level;
        }
    }
    level_tracks.back() = song.noise;
    d.levels = compress_patterns(level_tracks, tolerance);
    const std::vector<std::vector<std::uint8_t>> levels = expand_patterns(d.levels, steps);

    // ---- まとめた後の（式が実際に鳴らす）楽譜 ----
    d.song.rate = song.rate;
    d.song.tick = song.tick;
    for (std::size_t c = 0; c < song.pitched.size(); ++c) {
        d.song.pitched[c].resize(steps);
        for (std::size_t s = 0; s < steps; ++s) {
            const std::uint8_t level = levels[c][s];
            d.song.pitched[c][s] = (level == 0) ? Step{} : Step{notes[c][s], level};
        }
    }
    d.song.noise = levels.back();
    d.changed = count_differences(d.song, song);

    // ---- テーブル ----
    const Tuning tuning = make_tuning(song.rate);
    Program& program = d.program;
    program.tables.resize(kTableCount);
    for (const std::uint8_t increment : tuning.increments) {
        program.tables[kTableTuning] += static_cast<char>(increment);
    }
    program.tables[kTableWave] = triangle_table();
    program.tables[kTableNoise] = noise_table();
    for (std::size_t c = 0; c < song.pitched.size(); ++c) {
        program.tables[kTableNoteDict + c] = d.notes[c].patterns;
        program.tables[kTableNoteOrder + c] = d.notes[c].orders.front();
    }
    program.tables[kTableLevelDict] = d.levels.patterns;
    for (std::size_t c = 0; c < kTracks; ++c) {
        program.tables[kTableLevelOrder + c] = d.levels.orders[c];
    }

    // ---- 式 ----
    const double tick = static_cast<double>(song.tick);
    const double total = tick * static_cast<double>(steps);
    const NodePtr base = constant(kValueBase);
    const NodePtr time = t();
    // 楽譜の上の位置．ループするなら全体の長さで折り返す（位相は折り返さない t から作る）．
    const NodePtr position = loop ? mod(time, constant(total)) : time;
    const NodePtr step = idiv(position, constant(tick));
    const NodePtr block = idiv(position, constant(tick * kPatternSteps));
    const NodePtr in_block = mod(step, constant(kPatternSteps));

    // 辞書[パターン番号 * 8 + step % 8] - 35
    //   パターン番号 = 並び順[block] - 35                                         （1 文字のとき）
    //                = (並び順[block*2] - 35) * 92 + 並び順[block*2 + 1] - 35     （2 文字のとき）
    const auto lookup = [&](std::size_t dictionary, std::size_t order, int id_chars) {
        NodePtr pattern;
        if (id_chars == 1) {
            pattern = sub(index(order, block), base);
        } else {
            const NodePtr high_position = mul(block, constant(2));
            const NodePtr high = sub(index(order, high_position), base);
            const NodePtr low = sub(index(order, add(high_position, constant(1))), base);
            pattern = add(mul(high, constant(static_cast<double>(kMaxPatterns))), low);
        }
        return sub(index(dictionary, add(mul(pattern, constant(kPatternSteps)), in_block)), base);
    };

    // 位相：(t % 2^K) * 増分[音 % 12] << (音 / 12 | 0)．1 周期 = 2^K．
    // 先に t % 2^K を取るので 2^26 未満に収まり，JS でも C の int でも同じ値になる．
    const NodePtr reduced = mod(time, constant(static_cast<double>(std::uint64_t{1} << tuning.cycle_bits)));
    const auto phase = [&](std::size_t channel) {
        const NodePtr note = lookup(kTableNoteDict + channel, kTableNoteOrder + channel, d.notes[channel].id_chars);
        const NodePtr increment = index(kTableTuning, mod(note, constant(12)));
        return shl(mul(reduced, increment), idiv(note, constant(12)));
    };
    const auto level = [&](std::size_t channel) {
        return lookup(kTableLevelDict, kTableLevelOrder + channel, d.levels.id_chars);
    };
    // 0 / 1 のビットを -1 / +1 にする．
    const auto bipolar = [](NodePtr bit) { return sub(mul(std::move(bit), constant(2)), constant(1)); };
    const auto square = [&](std::size_t channel, int gain) {
        const NodePtr bit = mod(shr(phase(channel), constant(tuning.cycle_bits - 1)), constant(2));
        return mul(mul(bipolar(bit), level(channel)), constant(gain));
    };

    const NodePtr wave_index = mod(shr(phase(2), constant(tuning.cycle_bits - 6)), constant(kWaveSize));
    const NodePtr triangle = mul(sub(index(kTableWave, wave_index), constant(kWaveBias)), level(2));

    // ノイズ：乱数テーブルの (t % 768 / 6 | 0) 文字目の，下から t % 6 ビット目．
    const NodePtr noise_char = index(kTableNoise, idiv(mod(time, constant(kNoisePeriod)), constant(kNoiseBitsPerChar)));
    const NodePtr noise_bit_node =
        mod(shr(sub(noise_char, base), mod(time, constant(kNoiseBitsPerChar))), constant(2));
    const NodePtr noise = mul(mul(bipolar(noise_bit_node), level(3)), constant(kNoiseGain));

    const NodePtr mix =
        add(add(add(add(constant(128), square(0, kSquareGain0)), square(1, kSquareGain1)), triangle), noise);
    // ループしないときは，範囲外を引かせない（JS は NaN，C は未定義動作になる）．
    program.root = loop ? mix : cond(lt(time, constant(total)), mix, constant(128));
    return d;
}

std::optional<std::uint64_t> first_mismatch(const ir::Program& program, const Song& song, bool loop) {
    const ReferenceSynth synth(song);
    const std::uint64_t end = synth.total_samples() + song.tick;
    for (std::uint64_t t = 0; t <= end; ++t) {
        if (ir::output_byte(ir::eval(program, static_cast<double>(t))) != synth.byte(t, loop)) {
            return t;
        }
    }
    return std::nullopt;
}

}  // namespace w2b::distill
