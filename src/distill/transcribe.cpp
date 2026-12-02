// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/transcribe.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include "distill/key.hpp"
#include "distill/voices.hpp"

namespace w2b::distill {

namespace {

constexpr std::array<double, 3> kLevelSteps = {0.15, 0.4, 0.75};  // 確かさ（基準に対する割合）→ 音量 1 / 2 / 3
constexpr double kLeadBoost = 1.3;     // 旋律は 3 割大きく見積もって音量を決める（目立たせる）
constexpr std::uint8_t kHarmonyMaxLevel = 2;  // 伴奏の音量の上限（旋律より前に出さない）
constexpr double kNoiseFloor = 0.004;  // ノイズの基準の下限（曲全体のエネルギーの基準に対する割合）

// 選ばれた音を楽譜のステップにする．選ばれた音は必ず鳴らす（音量は 1 以上）．
Step to_step(const Candidate& voice, double boost, std::uint8_t max_level) {
    if (!(voice.strength > 0.0)) {
        return Step{};
    }
    const std::uint8_t level = quantize_level(voice.strength * boost, kLevelSteps);
    return Step{static_cast<std::uint8_t>(voice.note), std::clamp<std::uint8_t>(level, 1, max_level)};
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
    if (!(analysis.reference > 0.0)) {
        return song;  // 無音
    }

    const Voices voices = pick_voices(analysis, estimate_key(analysis));
    constexpr std::uint8_t kMaxLevel = kLevelCount - 1;
    for (std::size_t s = 0; s < steps; ++s) {
        song.pitched[0][s] = to_step(voices.lead[s], kLeadBoost, kMaxLevel);
        song.pitched[1][s] = to_step(voices.harmony[s], 1.0, kHarmonyMaxLevel);
        song.pitched[2][s] = to_step(voices.bass[s], 1.0, kMaxLevel);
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
