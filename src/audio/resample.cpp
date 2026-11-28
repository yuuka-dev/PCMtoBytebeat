// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/resample.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace w2b {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kStopbandDb = 80.0;      // 阻止域の減衰量
constexpr double kTransitionRatio = 0.1;  // 遷移帯域の幅（低い方のナイキスト周波数に対する比）

// 第 1 種 0 次変形ベッセル関数（級数展開）．
double bessel_i0(double x) {
    const double h = x * 0.5;
    double sum = 1.0;
    double term = 1.0;
    for (int k = 1; k < 200; ++k) {
        term *= (h / k) * (h / k);
        sum += term;
        if (term < sum * 1e-16) {
            break;
        }
    }
    return sum;
}

double sinc(double x) {
    if (std::abs(x) < 1e-12) {
        return 1.0;
    }
    const double px = kPi * x;
    return std::sin(px) / px;
}

}  // namespace

std::vector<float> resample(std::span<const float> in, std::uint32_t in_rate, std::uint32_t out_rate) {
    if (in_rate == 0 || out_rate == 0) {
        throw std::invalid_argument("sample rate must be positive");
    }
    if (in.empty()) {
        return {};
    }
    if (in_rate == out_rate) {
        return std::vector<float>(in.begin(), in.end());
    }

    // 出力 n 番目の入力上の位置は n * M / L（L / M は out_rate / in_rate の既約分数）．
    const std::uint64_t g = std::gcd(in_rate, out_rate);
    const std::uint64_t L = out_rate / g;
    const std::uint64_t M = in_rate / g;

    // 周波数は「入力 1 サンプルあたりの周期数」で表す．
    // f_n：低い方のナイキスト周波数．通過域端 0.9 f_n，カットオフ 0.95 f_n，阻止域端 f_n．
    const double f_n = 0.5 * static_cast<double>(std::min(in_rate, out_rate)) / in_rate;
    const double transition = kTransitionRatio * f_n;
    const double cutoff = f_n - 0.5 * transition;

    // Kaiser の設計式で β と長さを決める．half はフィルタの片側の長さ（入力サンプル数）．
    const double beta = 0.1102 * (kStopbandDb - 8.7);
    const double length = (kStopbandDb - 7.95) / (2.285 * 2.0 * kPi * transition);
    const std::int64_t half = static_cast<std::int64_t>(std::ceil(length / 2.0));
    const std::size_t taps = static_cast<std::size_t>(2 * half);
    const double i0_beta = bessel_i0(beta);

    // 位相（位置の小数部 = phase / L）ごとの係数．使う位相だけ遅延計算する．
    // j 番目の係数は，入力 k = ip - half + 1 + j に掛ける（ip は位置の整数部）．
    std::vector<std::vector<double>> phases(static_cast<std::size_t>(L));
    const auto coefficients = [&](std::uint64_t phase) -> const std::vector<double>& {
        std::vector<double>& c = phases[static_cast<std::size_t>(phase)];
        if (!c.empty()) {
            return c;
        }
        c.resize(taps);
        const double frac = static_cast<double>(phase) / static_cast<double>(L);
        double sum = 0.0;
        for (std::size_t j = 0; j < taps; ++j) {
            const double tau = frac + static_cast<double>(half - 1) - static_cast<double>(j);
            const double u = tau / static_cast<double>(half);
            const double window = (std::abs(u) >= 1.0) ? 0.0 : bessel_i0(beta * std::sqrt(1.0 - u * u)) / i0_beta;
            c[j] = 2.0 * cutoff * sinc(2.0 * cutoff * tau) * window;
            sum += c[j];
        }
        // 位相ごとに係数和を 1 にそろえる（DC ゲイン 1）．
        for (double& v : c) {
            v /= sum;
        }
        return c;
    };

    const std::uint64_t in_len = in.size();
    const std::uint64_t out_len = (in_len * L + M - 1) / M;
    std::vector<float> out(static_cast<std::size_t>(out_len));

    for (std::uint64_t n = 0; n < out_len; ++n) {
        const std::uint64_t pos = n * M;
        const std::int64_t ip = static_cast<std::int64_t>(pos / L);
        const std::vector<double>& c = coefficients(pos % L);

        // 入力の範囲外はゼロ延長なので，範囲内の係数だけ足す．
        const std::int64_t k0 = ip - half + 1;
        const std::int64_t j_begin = std::max<std::int64_t>(0, -k0);
        const std::int64_t j_end =
            std::min<std::int64_t>(static_cast<std::int64_t>(taps), static_cast<std::int64_t>(in_len) - k0);
        double acc = 0.0;
        for (std::int64_t j = j_begin; j < j_end; ++j) {
            acc += c[static_cast<std::size_t>(j)] * in[static_cast<std::size_t>(k0 + j)];
        }
        out[static_cast<std::size_t>(n)] = static_cast<float>(acc);
    }
    return out;
}

}  // namespace w2b
