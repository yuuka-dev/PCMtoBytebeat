// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill_fixtures.hpp"

#include <array>
#include <cmath>

namespace dfx {

using w2b::distill::Song;
using w2b::distill::Step;

Song empty_song(std::size_t steps, std::uint32_t tick, std::uint32_t rate) {
    Song song;
    song.rate = rate;
    song.tick = tick;
    for (auto& track : song.pitched) {
        track.assign(steps, Step{});
    }
    song.noise.assign(steps, 0);
    return song;
}

Song fixture_song(std::uint32_t tick, std::uint32_t rate) {
    // 旋律．0 は休符．
    static constexpr std::array<std::uint8_t, 64> kMelody = {
        40, 40, 0,  43, 45, 45, 43, 40, 38, 38, 0,  36, 38, 40, 0,  0,   // Am
        41, 41, 0,  45, 48, 48, 45, 41, 40, 40, 0,  38, 36, 38, 0,  0,   // F
        43, 43, 0,  40, 36, 36, 40, 43, 48, 48, 0,  47, 45, 43, 0,  0,   // C
        38, 38, 0,  43, 47, 47, 43, 38, 35, 35, 38, 35, 33, 33, 33, 0};  // G
    // 小節ごとの低音の根音と，分散和音の 3 音．
    static constexpr std::array<std::uint8_t, 4> kRoots = {9, 5, 12, 7};
    static constexpr std::array<std::array<std::uint8_t, 3>, 4> kChords = {
        {{21, 24, 28}, {21, 24, 29}, {24, 28, 31}, {23, 26, 31}}};

    Song song = empty_song(64, tick, rate);
    for (std::size_t s = 0; s < 64; ++s) {
        const std::size_t bar = s / 16;

        // Ch0：同じ音が続くときは 2 ステップ目から音量を下げる．
        if (kMelody[s] != 0) {
            const bool held = s > 0 && kMelody[s - 1] == kMelody[s];
            song.pitched[0][s] = Step{kMelody[s], static_cast<std::uint8_t>(held ? 2 : 3)};
        }

        // Ch1：2 ステップごとに和音の音を順に鳴らす．
        song.pitched[1][s] = Step{kChords[bar][(s / 2) % 3], static_cast<std::uint8_t>(s % 2 == 0 ? 2 : 1)};

        // Ch2：根音 3 ステップ → 休符 → 5 度上 2 ステップ → 休符 2 ステップ．
        const std::size_t k = s % 8;
        if (k < 3) {
            song.pitched[2][s] = Step{kRoots[bar], static_cast<std::uint8_t>(3 - k)};
        } else if (k == 4 || k == 5) {
            song.pitched[2][s] =
                Step{static_cast<std::uint8_t>(kRoots[bar] + 7), static_cast<std::uint8_t>(k == 4 ? 3 : 2)};
        }

        // ノイズ：8 ステップの頭と真ん中．
        song.noise[s] = static_cast<std::uint8_t>(k == 4 ? 3 : (k == 0 ? 2 : 0));
    }
    return song;
}

Song random_song(std::size_t steps, std::uint32_t tick, std::uint32_t seed) {
    std::uint32_t state = seed;
    const auto next = [&state](std::uint32_t range) {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) % range;
    };

    Song song = empty_song(steps, tick);
    for (std::size_t s = 0; s < steps; ++s) {
        for (std::size_t c = 0; c < song.pitched.size(); ++c) {
            const auto level = static_cast<std::uint8_t>(next(4));
            const auto note = static_cast<std::uint8_t>(next(60));
            song.pitched[c][s] = (level == 0) ? Step{} : Step{note, level};
        }
        song.noise[s] = static_cast<std::uint8_t>(next(4));
    }
    return song;
}

std::vector<float> render_clean(const Song& song) {
    using namespace w2b::distill;
    constexpr double kPi = 3.14159265358979323846;
    const std::size_t steps = step_count(song);
    const Tuning tuning = make_tuning(song.rate);
    const double nyquist = song.rate / 2.0;
    std::vector<float> out(steps * song.tick, 0.0f);
    std::uint32_t state = 777;

    for (std::size_t s = 0; s < steps; ++s) {
        for (std::size_t c = 0; c < song.pitched.size(); ++c) {
            const Step step = song.pitched[c][s];
            if (step.level == 0) {
                continue;
            }
            const double freq = note_frequency(tuning, song.rate, step.note);
            const double gain = (c == 0 ? kSquareGain0 : c == 1 ? kSquareGain1 : kTriangleAmplitude) * step.level / 128.0;
            for (std::uint32_t i = 0; i < song.tick; ++i) {
                // 音が続くステップでも位相がつながるよう，曲の先頭からの時刻で位相を決める．
                const double time = static_cast<double>(s * song.tick + i) / song.rate;
                double v = 0.0;
                for (int h = 1; freq * h < 0.95 * nyquist; h += 2) {
                    const double partial = std::sin(2.0 * kPi * freq * h * time);
                    if (c == 2) {
                        v += 8.0 / (kPi * kPi) * ((h / 2) % 2 == 0 ? 1.0 : -1.0) * partial / (h * h);
                    } else {
                        v += 4.0 / kPi * partial / h;
                    }
                }
                out[s * song.tick + i] += static_cast<float>(gain * v);
            }
        }
        if (song.noise[s] != 0) {
            // 一様乱数．分散を ±1 の乱数ビットと同じにする（振幅 √3 倍）．
            const double gain = kNoiseGain * song.noise[s] / 128.0 * std::sqrt(3.0);
            for (std::uint32_t i = 0; i < song.tick; ++i) {
                state = state * 1664525u + 1013904223u;
                out[s * song.tick + i] += static_cast<float>(gain * (static_cast<double>(state >> 8) / 8388608.0 - 1.0));
            }
        }
    }
    return out;
}

}  // namespace dfx
