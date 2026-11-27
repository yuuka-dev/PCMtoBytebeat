// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cmath>
#include <limits>
#include <set>
#include <stdexcept>
#include <vector>

#include "audio/quantize.hpp"
#include "fixtures.hpp"

using w2b::dequantize;
using w2b::Dither;
using w2b::output_byte_of;
using w2b::quantize;

namespace {

std::uint8_t quantize_one(float x, int bits) {
    const std::vector<float> in = {x};
    return quantize(in, bits, Dither::None).at(0);
}

}  // namespace

TEST_CASE("Q1: 6bit は全 64 コードが往復する") {
    for (int code = 0; code < 64; ++code) {
        CAPTURE(code);
        CHECK(quantize_one(dequantize(static_cast<std::uint8_t>(code), 6), 6) == code);
    }
}

TEST_CASE("Q2: 8bit は全 256 コードが往復する") {
    for (int code = 0; code < 256; ++code) {
        CAPTURE(code);
        CHECK(quantize_one(dequantize(static_cast<std::uint8_t>(code), 8), 8) == code);
    }
}

TEST_CASE("Q3: 境界値") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    SUBCASE("6bit") {
        CHECK(quantize_one(0.0f, 6) == 32);
        CHECK(quantize_one(1.0f, 6) == 63);
        CHECK(quantize_one(-1.0f, 6) == 1);
        CHECK(quantize_one(2.0f, 6) == 63);
        CHECK(quantize_one(-2.0f, 6) == 0);
        CHECK(quantize_one(nan, 6) == 32);
        CHECK(quantize_one(inf, 6) == 63);
        CHECK(quantize_one(-inf, 6) == 0);
    }
    SUBCASE("8bit") {
        CHECK(quantize_one(0.0f, 8) == 128);
        CHECK(quantize_one(1.0f, 8) == 255);
        CHECK(quantize_one(-1.0f, 8) == 1);
        CHECK(quantize_one(2.0f, 8) == 255);
        CHECK(quantize_one(-2.0f, 8) == 0);
        CHECK(quantize_one(nan, 8) == 128);
    }
    SUBCASE("6 / 8 以外のビット深度は拒否する") {
        const std::vector<float> in = {0.0f};
        CHECK_THROWS_AS(quantize(in, 7, Dither::None), std::invalid_argument);
        CHECK_THROWS_AS(dequantize(0, 16), std::invalid_argument);
        CHECK_THROWS_AS(output_byte_of(0, 4), std::invalid_argument);
    }
}

TEST_CASE("Q4: フルスケール矩形波は両端のコードだけになる") {
    const auto codes = quantize(fx::square(100.0, 1.0, 8000, 8000), 6, Dither::None);

    const std::set<std::uint8_t> used(codes.begin(), codes.end());
    CHECK(used == std::set<std::uint8_t>{1, 63});
}

TEST_CASE("Q5: TPDF ディザは同じ入力に対して毎回同じ結果を返す") {
    const auto in = fx::sine(440.0, 0.3, 8000, 8000);

    const auto a = quantize(in, 6, Dither::Tpdf);
    const auto b = quantize(in, 6, Dither::Tpdf);

    CHECK(a == b);
    CHECK(a != quantize(in, 6, Dither::None));
}

TEST_CASE("Q6: TPDF ディザは 1 LSB 未満の DC を平均として保つ") {
    // 0.3 LSB の DC．ディザなしだと中点（32）に張り付く．
    const auto in = fx::constant(0.3f / 31.0f, 100000);

    SUBCASE("ディザなし") {
        const auto codes = quantize(in, 6, Dither::None);
        const std::set<std::uint8_t> used(codes.begin(), codes.end());
        CHECK(used == std::set<std::uint8_t>{32});
    }
    SUBCASE("TPDF") {
        const auto codes = quantize(in, 6, Dither::Tpdf);
        double sum = 0.0;
        int out_of_range = 0;
        for (const std::uint8_t c : codes) {
            sum += static_cast<double>(c) - 32.0;
            out_of_range += (c < 31 || c > 33) ? 1 : 0;
        }
        CHECK(out_of_range == 0);
        const double mean = sum / static_cast<double>(codes.size());
        CHECK(std::abs(mean - 0.3) <= 0.02);
    }
}

TEST_CASE("Q7: 出力バイトは 6bit が code<<2，8bit が code") {
    CHECK(output_byte_of(0, 6) == 0);
    CHECK(output_byte_of(32, 6) == 128);
    CHECK(output_byte_of(63, 6) == 252);
    CHECK(output_byte_of(0, 8) == 0);
    CHECK(output_byte_of(128, 8) == 128);
    CHECK(output_byte_of(255, 8) == 255);
}
