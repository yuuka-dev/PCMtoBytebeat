// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/tempo.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

#include "audio/fft.hpp"

namespace w2b::distill {

namespace {

// オンセットの強さ：フレームごとの，パワースペクトルが前のフレームから増えた分の合計．
// （振幅の合計で測ると，窓の途中で音が始まるフレームの「にじみ」を大きく数えてしまい，時刻が早めにずれる．）
// strength[j] の時刻（サンプル）は first + j·hop．
struct Onsets {
    std::vector<double> strength;
    double hop = 0.0;
    double first = 0.0;
};

Onsets onset_strength(std::span<const float> audio, std::uint32_t rate) {
    // 窓は約 64 ms 以下の 2 のべき（8000 Hz で 512），ずらし幅はその 1/4．
    std::size_t window = 64;
    while (static_cast<double>(window * 2) <= 0.064 * rate) {
        window *= 2;
    }
    const std::size_t hop = window / 4;

    Onsets onsets;
    onsets.hop = static_cast<double>(hop);
    // 音が立ち上がると，窓の中央をまたぐ 2 フレームの間でパワーがいちばん増える．
    onsets.first = static_cast<double>(window) / 2.0 - static_cast<double>(hop) / 2.0;
    if (audio.size() < window) {
        return onsets;
    }
    const std::size_t count = (audio.size() - window) / hop + 1;
    onsets.strength.assign(count, 0.0);
    std::vector<double> previous;
    for (std::size_t j = 0; j < count; ++j) {
        std::vector<double> power = magnitude_spectrum(audio.subspan(j * hop, window), window);
        for (double& v : power) {
            v *= v;
        }
        if (j > 0) {
            double sum = 0.0;
            for (std::size_t k = 0; k < power.size(); ++k) {
                sum += std::max(0.0, power[k] - previous[k]);
            }
            onsets.strength[j] = sum;
        }
        previous = std::move(power);
    }
    return onsets;
}

// 小数の位置の値（線形補間）．範囲外は 0．
double sample_at(const std::vector<double>& x, double position) {
    if (position < 0.0 || x.empty()) {
        return 0.0;
    }
    const double floor_position = std::floor(position);
    const std::size_t i = static_cast<std::size_t>(floor_position);
    if (i + 1 >= x.size()) {
        return (i < x.size()) ? x[i] : 0.0;
    }
    const double frac = position - floor_position;
    return x[i] * (1.0 - frac) + x[i + 1] * frac;
}

// 間隔 period（フレーム単位）の格子に乗るオンセットの強さの平均．phase は最初の格子点の位置（フレーム単位）．
double comb_mean(const std::vector<double>& strength, double period, double phase) {
    double sum = 0.0;
    std::size_t points = 0;
    for (double position = phase; position < static_cast<double>(strength.size()); position += period) {
        sum += sample_at(strength, position);
        ++points;
    }
    return (points == 0) ? 0.0 : sum / static_cast<double>(points);
}

// 格子の位置を phases 等分で試した中の，comb_mean の最大値と，そのときの位置．
struct CombPeak {
    double value = 0.0;
    double phase = 0.0;
};

CombPeak best_phase(const std::vector<double>& strength, double period, int phases) {
    CombPeak best;
    for (int i = 0; i < phases; ++i) {
        const double phase = period * static_cast<double>(i) / static_cast<double>(phases);
        const double value = comb_mean(strength, period, phase);
        if (value > best.value) {
            best = {value, phase};
        }
    }
    return best;
}

// 自己相関から大まかなテンポを選ぶ：拍・2 拍・4 拍ぶんずらした位置の自己相関の和が最大のテンポ．
double coarse_bpm(const Onsets& onsets, std::uint32_t rate) {
    const std::vector<double>& s = onsets.strength;
    double mean = 0.0;
    for (const double v : s) {
        mean += v;
    }
    mean /= static_cast<double>(s.size());

    const double frames_per_minute = 60.0 * rate / onsets.hop;
    const std::size_t max_lag =
        std::min(s.size() - 1, static_cast<std::size_t>(std::ceil(4.0 * frames_per_minute / kMinBpm)) + 2);
    std::vector<double> correlation(max_lag + 1, 0.0);
    for (std::size_t lag = 1; lag <= max_lag; ++lag) {
        double sum = 0.0;
        for (std::size_t j = 0; j + lag < s.size(); ++j) {
            sum += (s[j] - mean) * (s[j + lag] - mean);
        }
        correlation[lag] = sum / static_cast<double>(s.size());
    }

    double best_bpm = 120.0;
    double best_score = -1.0;
    for (double bpm = kMinBpm; bpm <= kMaxBpm; bpm += 0.25) {
        const double period = frames_per_minute / bpm;
        double score = 0.0;
        for (const double multiple : {1.0, 2.0, 4.0}) {
            score += sample_at(correlation, multiple * period);
        }
        if (score > best_score) {
            best_score = score;
            best_bpm = bpm;
        }
    }
    return best_bpm;
}

// 大まかなテンポの ±2 % を 0.01 BPM 刻みで調べ，ステップの格子にオンセットがいちばんよく乗るテンポを選ぶ．
double refine_bpm(const Onsets& onsets, std::uint32_t rate, double coarse) {
    const double frames_per_minute = 60.0 * rate / onsets.hop;
    double best_bpm = coarse;
    double best_value = -1.0;
    for (double bpm = coarse * 0.98; bpm <= coarse * 1.02; bpm += 0.01) {
        const double period = frames_per_minute / (bpm * kStepsPerBeat);
        const double value = best_phase(onsets.strength, period, 32).value;
        if (value > best_value) {
            best_value = value;
            best_bpm = bpm;
        }
    }
    return best_bpm;
}

}  // namespace

Tempo estimate_tempo(std::span<const float> audio, std::uint32_t rate, std::optional<double> bpm) {
    if (bpm && !(*bpm > 0.0 && std::isfinite(*bpm))) {
        throw std::runtime_error("the tempo must be a positive number");
    }
    if (rate == 0 || audio.size() < rate) {
        throw std::runtime_error("the input is too short to find the tempo (less than 1 second)");
    }
    const Onsets onsets = onset_strength(audio, rate);
    const double total = [&] {
        double sum = 0.0;
        for (const double v : onsets.strength) {
            sum += v;
        }
        return sum;
    }();
    if (onsets.strength.size() < 8 || !(total > 0.0)) {
        throw std::runtime_error("cannot find the tempo: the input is silent");
    }

    Tempo tempo;
    if (bpm) {
        tempo.bpm = *bpm;
    } else {
        tempo.bpm = refine_bpm(onsets, rate, coarse_bpm(onsets, rate));
        tempo.estimated = true;
    }
    tempo.grid.tick = 60.0 * rate / (tempo.bpm * kStepsPerBeat);

    // ステップの位置：格子を 1 ステップの中で細かくずらし，オンセットがいちばんよく乗る所．
    const double period = tempo.grid.tick / onsets.hop;
    const double phase = best_phase(onsets.strength, period, 128).phase;
    tempo.grid.offset = std::fmod(onsets.first + phase * onsets.hop, tempo.grid.tick);
    // 入力の先頭にいちばん近い境目を最初のステップにする．
    // 0 以上にそろえると，先頭から始まる曲で境目が「tick の少し手前」と出たときに，最初の 1 ステップを丸ごと捨ててしまう．
    if (tempo.grid.offset >= tempo.grid.tick / 2.0) {
        tempo.grid.offset -= tempo.grid.tick;
    }
    return tempo;
}

}  // namespace w2b::distill
