// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "audio/normalize.hpp"
#include "fixtures.hpp"

using w2b::normalize_peak;

namespace {

float peak_of(const std::vector<float>& x) {
    float peak = 0.0f;
    for (const float v : x) {
        if (std::isfinite(v)) {
            peak = std::max(peak, std::abs(v));
        }
    }
    return peak;
}

}  // namespace

TEST_CASE("N1: 小さい音はピークが 1.0 になるまで持ち上げる") {
    std::vector<float> x = {0.0f, 0.25f, -0.5f, 0.125f};

    const double gain = normalize_peak(x);

    CHECK(gain == doctest::Approx(2.0));
    CHECK(x == std::vector<float>{0.0f, 0.5f, -1.0f, 0.25f});
}

TEST_CASE("N2: 1.0 を超える音はピークが 1.0 になるまで下げる") {
    auto x = fx::sine(1000.0, 1.5, 8000, 800, 0.1);

    const double gain = normalize_peak(x);

    CHECK(gain < 1.0);
    CHECK(peak_of(x) == doctest::Approx(1.0));
}

TEST_CASE("N3: 無音と空は何もしない") {
    std::vector<float> silence(100, 0.0f);
    std::vector<float> empty;

    CHECK(normalize_peak(silence) == 1.0);
    CHECK(normalize_peak(empty) == 1.0);
    CHECK(peak_of(silence) == 0.0f);
}

TEST_CASE("N4: NaN と inf はピークの計算から除く") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    std::vector<float> x = {0.5f, nan, -0.25f, inf};

    const double gain = normalize_peak(x);

    CHECK(gain == doctest::Approx(2.0));
    CHECK(x[0] == 1.0f);
    CHECK(std::isnan(x[1]));
    CHECK(x[2] == -0.5f);
    CHECK(std::isinf(x[3]));
}
