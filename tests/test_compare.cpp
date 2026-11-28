// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "audio/compare.hpp"
#include "fixtures.hpp"

using w2b::compare;
using w2b::Comparison;

TEST_CASE("S1: 同じ信号は誤差 0（SNR は +inf）") {
    const auto x = fx::sine(997.0, 0.5, 8000, 8000);

    const Comparison c = compare(x, x);

    CHECK(std::isinf(c.snr_db));
    CHECK(c.snr_db > 0.0);
    CHECK(c.gain == doctest::Approx(1.0));
    CHECK(c.offset == doctest::Approx(0.0));
    CHECK(c.count == 8000);
}

TEST_CASE("S2: 音量と直流のずれは誤差に数えない") {
    const auto x = fx::sine(997.0, 0.5, 8000, 8000);
    std::vector<float> y(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
        y[i] = 0.5f * x[i] + 0.1f;
    }

    const Comparison c = compare(x, y);

    CHECK(c.snr_db > 100.0);
    CHECK(c.gain == doctest::Approx(2.0).epsilon(1e-6));
    CHECK(c.offset == doctest::Approx(-0.2).epsilon(1e-5));
}

TEST_CASE("S3: 振幅が 1/100 の雑音が乗っていれば 40 dB") {
    const auto x = fx::sine(997.0, 0.5, 8000, 8000);
    const auto noise = fx::sine(1531.0, 0.005, 8000, 8000);
    std::vector<float> y(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
        y[i] = x[i] + noise[i];
    }

    const Comparison c = compare(x, y);

    CHECK(c.snr_db == doctest::Approx(40.0).epsilon(0.0025));  // ±0.1 dB
    CHECK(c.gain == doctest::Approx(1.0).epsilon(0.001));
}

TEST_CASE("S4: 測れない場合") {
    const auto x = fx::sine(997.0, 0.5, 8000, 800);
    const std::vector<float> silence(800, 0.0f);
    const std::vector<float> dc(801, 0.1f);  // 0.1 は 2 進で割り切れない（平均に丸め誤差が出る）

    SUBCASE("参照が無音") {
        CHECK(std::isnan(compare(silence, x).snr_db));
    }
    SUBCASE("参照が定数") {
        CHECK(std::isnan(compare(dc, x).snr_db));
    }
    SUBCASE("比べる信号が定数なら何も説明できていない（0 dB）") {
        const Comparison c = compare(x, dc);
        CHECK(c.snr_db == doctest::Approx(0.0));
        CHECK(c.gain == 0.0);
        CHECK(c.count == 800);
    }
    SUBCASE("どちらも空") {
        const Comparison c = compare({}, {});
        CHECK(std::isnan(c.snr_db));
        CHECK(c.count == 0);
    }
}

TEST_CASE("S5: 長さが違えば短いほうに合わせる") {
    const auto x = fx::sine(997.0, 0.5, 8000, 8000);
    const std::vector<float> head(x.begin(), x.begin() + 3000);

    CHECK(compare(x, head).count == 3000);
    CHECK(compare(head, x).count == 3000);
    CHECK(std::isinf(compare(x, head).snr_db));
}

TEST_CASE("S6: 有限でないサンプルは飛ばす") {
    auto x = fx::sine(997.0, 0.5, 8000, 1000);
    auto y = x;
    x[10] = std::numeric_limits<float>::quiet_NaN();
    y[20] = std::numeric_limits<float>::infinity();

    const Comparison c = compare(x, y);

    CHECK(c.count == 998);
    CHECK(std::isinf(c.snr_db));
}
