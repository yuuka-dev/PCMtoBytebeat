// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/loop.hpp"

#include <stdexcept>
#include <vector>

namespace w2b::distill {

std::optional<LoopPoint> find_loop(const Song& song) {
    const std::size_t steps = step_count(song);
    constexpr double kNearBest = 0.02;
    constexpr std::size_t kMinPairs = 16;  // 比べられる組がこれより少ない周期は判断しない

    std::vector<LoopPoint> candidates;
    double best = 2.0;
    for (std::size_t period = kMinLoopSteps; period * 2 <= steps; ++period) {
        std::size_t pairs = 0;
        std::size_t different = 0;
        for (const auto& track : song.pitched) {
            for (std::size_t s = 0; s + period < steps; ++s) {
                const Step a = track[s];
                const Step b = track[s + period];
                if (a.level == 0 && b.level == 0) {
                    continue;
                }
                ++pairs;
                if ((a.level == 0) != (b.level == 0) || a.note != b.note) {
                    ++different;
                }
            }
        }
        if (pairs < kMinPairs) {
            continue;
        }
        const double mismatch = static_cast<double>(different) / static_cast<double>(pairs);
        candidates.push_back({period, mismatch});
        if (mismatch < best) {
            best = mismatch;
        }
    }
    if (best > kMaxLoopMismatch) {
        return std::nullopt;
    }
    for (const LoopPoint& candidate : candidates) {  // 周期の短い順に並んでいる
        if (candidate.mismatch <= best + kNearBest) {
            return candidate;
        }
    }
    return std::nullopt;
}

Song first_steps(const Song& song, std::size_t steps) {
    if (steps == 0 || steps > step_count(song)) {
        throw std::invalid_argument("first_steps: steps is out of range");
    }
    Song out;
    out.rate = song.rate;
    out.tick = song.tick;
    for (std::size_t c = 0; c < song.pitched.size(); ++c) {
        out.pitched[c].assign(song.pitched[c].begin(), song.pitched[c].begin() + static_cast<std::ptrdiff_t>(steps));
    }
    out.noise.assign(song.noise.begin(), song.noise.begin() + static_cast<std::ptrdiff_t>(steps));
    return out;
}

}  // namespace w2b::distill
