// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/compare.hpp"

#include <algorithm>
#include <cmath>

namespace w2b {

Comparison compare(std::span<const float> reference, std::span<const float> test) {
    const std::size_t n = std::min(reference.size(), test.size());
    const auto usable = [&](std::size_t i) { return std::isfinite(reference[i]) && std::isfinite(test[i]); };

    Comparison result;

    // 平均．最初のサンプルからの差で足し上げる（定数の信号なら差がすべて 0 になり，
    // 丸め誤差で「わずかに揺れている」と誤って判定しない）．
    double base_x = 0.0;
    double base_y = 0.0;
    double sum_x = 0.0;
    double sum_y = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (!usable(i)) {
            continue;
        }
        if (result.count == 0) {
            base_x = reference[i];
            base_y = test[i];
        }
        sum_x += reference[i] - base_x;
        sum_y += test[i] - base_y;
        ++result.count;
    }
    if (result.count == 0) {
        return result;
    }
    const double mean_x = base_x + sum_x / static_cast<double>(result.count);
    const double mean_y = base_y + sum_y / static_cast<double>(result.count);

    // x ≈ gain·y + offset の最小二乗解．
    double sxx = 0.0;
    double syy = 0.0;
    double sxy = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (usable(i)) {
            const double dx = reference[i] - mean_x;
            const double dy = test[i] - mean_y;
            sxx += dx * dx;
            syy += dy * dy;
            sxy += dx * dy;
        }
    }
    result.gain = (syy > 0.0) ? sxy / syy : 0.0;
    result.offset = mean_x - result.gain * mean_y;

    // 残った誤差は式から直接足し上げる（sxx - gain·sxy は桁落ちする）．
    double error = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        if (usable(i)) {
            const double e = reference[i] - result.gain * test[i] - result.offset;
            error += e * e;
        }
    }

    if (sxx <= 0.0) {
        return result;  // 参照が無音か定数：SNR は定義できない（NaN のまま）
    }
    result.snr_db = (error <= 0.0) ? std::numeric_limits<double>::infinity() : 10.0 * std::log10(sxx / error);
    return result;
}

}  // namespace w2b
