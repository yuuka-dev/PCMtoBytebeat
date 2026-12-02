// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/transcribe.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

namespace w2b::distill {

namespace {

constexpr std::array<double, 3> kLevelSteps = {0.15, 0.4, 0.75};  // 基準に対する割合 → 音量 1 / 2 / 3
constexpr double kNoiseFloor = 0.004;  // ノイズの基準の下限（曲全体のエネルギーの基準に対する割合）

// 前後が同じ音で，真ん中だけオクターブ違う音は，前後に合わせる（オクターブの取り違えを直す）．
void fix_octave_slips(std::vector<Step>& track) {
    for (std::size_t s = 1; s + 1 < track.size(); ++s) {
        const Step before = track[s - 1];
        const Step after = track[s + 1];
        if (before.level == 0 || after.level == 0 || track[s].level == 0 || before.note != after.note) {
            continue;
        }
        const int difference = std::abs(static_cast<int>(track[s].note) - static_cast<int>(before.note));
        if (difference == 12 || difference == 24) {
            track[s].note = before.note;
        }
    }
}

}  // namespace

Song arrange_chiptune(const Analysis& analysis) {
    const std::size_t steps = analysis.steps.size();
    Song song;
    song.rate = analysis.rate;
    song.tick = analysis.tick;
    for (auto& track : song.pitched) {
        track.assign(steps, Step{});
    }
    song.noise.assign(steps, 0);
    const double reference = analysis.reference;
    if (!(reference > 0.0)) {
        return song;  // 無音
    }

    const auto to_step = [reference](const Candidate& pick) {
        const std::uint8_t level = quantize_level(pick.strength / reference, kLevelSteps);
        return (level == 0) ? Step{} : Step{static_cast<std::uint8_t>(pick.note), level};
    };
    for (std::size_t s = 0; s < steps; ++s) {
        const StepFeatures& features = analysis.steps[s];
        song.pitched[2][s] = to_step(features.bass);
        Step first = to_step(features.upper[0]);
        Step second = to_step(features.upper[1]);
        // 高いほうを Ch0，低いほうを Ch1．1 音だけなら Ch0．
        if (second.level > 0 && (first.level == 0 || second.note > first.note)) {
            std::swap(first, second);
        }
        song.pitched[0][s] = first;
        song.pitched[1][s] = second;
    }
    for (auto& track : song.pitched) {
        fix_octave_slips(track);
    }

    // ノイズ：高域の雑音が「直前」と「前後の中央値」の両方を超えて増えたステップ．
    // 8000 Hz では打楽器の高域がほとんど残らず，曲全体のエネルギーに対する割合では小さすぎて拾えないので，
    // 曲の中の大きい立ち上がりに対する割合で音量を決める（onset_levels）．
    if (analysis.total_reference > 0.0) {
        std::vector<double> noise(steps);
        for (std::size_t s = 0; s < steps; ++s) {
            noise[s] = analysis.steps[s].noise_energy;
        }
        song.noise = onset_levels(noise, kNoiseFloor * analysis.total_reference);
    }
    return song;
}

Song transcribe(std::span<const float> audio, std::uint32_t rate, const Grid& grid) {
    return arrange_chiptune(analyze(audio, rate, grid));
}

}  // namespace w2b::distill
