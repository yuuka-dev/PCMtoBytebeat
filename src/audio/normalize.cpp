// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/normalize.hpp"

#include <algorithm>
#include <cmath>

namespace w2b {

double normalize_peak(std::span<float> samples) {
    double peak = 0.0;
    for (const float v : samples) {
        if (std::isfinite(v)) {
            peak = std::max(peak, std::abs(static_cast<double>(v)));
        }
    }
    if (peak == 0.0) {
        return 1.0;  // 空か無音．持ち上げるものが無い
    }
    const double gain = 1.0 / peak;
    for (float& v : samples) {
        v = static_cast<float>(v * gain);
    }
    return gain;
}

}  // namespace w2b
