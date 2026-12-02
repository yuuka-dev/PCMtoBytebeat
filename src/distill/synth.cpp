// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/synth.hpp"

#include <stdexcept>
#include <string>
#include <vector>

#include "distill/pattern_ir.hpp"

namespace w2b::distill {

namespace {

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
        const std::vector<std::vector<std::uint8_t>> one = {fill_rest_notes(song.pitched[c])};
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
    const ScorePosition at = score_position(song.tick, steps, loop, tuning.cycle_bits);
    const auto phase = [&](std::size_t channel) {
        const NodePtr note =
            pattern_lookup(at, kTableNoteDict + channel, kTableNoteOrder + channel, d.notes[channel].id_chars);
        return note_phase(at, note, kTableTuning);
    };
    const auto level = [&](std::size_t channel) {
        return pattern_lookup(at, kTableLevelDict, kTableLevelOrder + channel, d.levels.id_chars);
    };
    const auto square = [&](std::size_t channel, int gain) {
        const NodePtr bit = mod(shr(phase(channel), constant(tuning.cycle_bits - 1)), constant(2));
        return mul(mul(bipolar(bit), level(channel)), constant(gain));
    };

    const NodePtr wave_index = mod(shr(phase(2), constant(tuning.cycle_bits - 6)), constant(kWaveSize));
    const NodePtr triangle = mul(sub(index(kTableWave, wave_index), constant(kWaveBias)), level(2));
    const NodePtr noise = mul(mul(bipolar(noise_bit_node(at, kTableNoise)), level(3)), constant(kNoiseGain));

    const NodePtr mix =
        add(add(add(add(constant(128), square(0, kSquareGain0)), square(1, kSquareGain1)), triangle), noise);
    // ループしないときは，範囲外を引かせない（JS は NaN，C は未定義動作になる）．
    const double total = static_cast<double>(song.tick) * static_cast<double>(steps);
    program.root = loop ? mix : cond(lt(at.time, constant(total)), mix, constant(128));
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
