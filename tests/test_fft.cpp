// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include "audio/fft.hpp"
#include "fixtures.hpp"

using w2b::fft;
using w2b::magnitude_spectrum;

namespace {

// 定義どおりの DFT（照合用）．
std::vector<std::complex<double>> naive_dft(const std::vector<std::complex<double>>& x) {
    const std::size_t n = x.size();
    std::vector<std::complex<double>> out(n);
    for (std::size_t k = 0; k < n; ++k) {
        std::complex<double> sum = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double angle = -2.0 * fx::kPi * static_cast<double>(k * i) / static_cast<double>(n);
            sum += x[i] * std::complex<double>(std::cos(angle), std::sin(angle));
        }
        out[k] = sum;
    }
    return out;
}

}  // namespace

TEST_CASE("F1: インパルスのスペクトルは平坦") {
    std::vector<std::complex<double>> x(64, 0.0);
    x[0] = 1.0;

    fft(x);

    for (const auto& v : x) {
        CHECK(v.real() == doctest::Approx(1.0));
        CHECK(v.imag() == doctest::Approx(0.0));
    }
}

TEST_CASE("F1: ビン 5 のサインはビン 5 と 59 だけが立つ") {
    const std::size_t n = 64;
    std::vector<std::complex<double>> x(n);
    for (std::size_t i = 0; i < n; ++i) {
        x[i] = std::sin(2.0 * fx::kPi * 5.0 * static_cast<double>(i) / static_cast<double>(n));
    }

    fft(x);

    for (std::size_t k = 0; k < n; ++k) {
        const double expected = (k == 5 || k == n - 5) ? 32.0 : 0.0;
        CHECK(std::abs(x[k]) == doctest::Approx(expected).epsilon(1e-9));
    }
}

TEST_CASE("F1: 乱数の入力で素朴な DFT と一致する") {
    for (const std::size_t n : {std::size_t{1}, std::size_t{2}, std::size_t{8}, std::size_t{64}}) {
        CAPTURE(n);
        std::vector<std::complex<double>> x(n);
        std::uint32_t state = 12345;
        for (auto& v : x) {
            state = state * 1664525u + 1013904223u;
            const double re = static_cast<double>(state >> 8) / 16777216.0 - 0.5;
            state = state * 1664525u + 1013904223u;
            const double im = static_cast<double>(state >> 8) / 16777216.0 - 0.5;
            v = {re, im};
        }
        const auto expected = naive_dft(x);

        fft(x);

        for (std::size_t k = 0; k < n; ++k) {
            CHECK(std::abs(x[k] - expected[k]) < 1e-9);
        }
    }
}

TEST_CASE("F2: 長さが 2 のべきでなければ例外") {
    for (const std::size_t n : {std::size_t{0}, std::size_t{3}, std::size_t{100}}) {
        CAPTURE(n);
        std::vector<std::complex<double>> x(n);
        CHECK_THROWS_AS(fft(x), std::invalid_argument);
    }
}

TEST_CASE("F3: 1 kHz のサインは 1 kHz のビンが最大になる") {
    const auto x = fx::sine(1000.0, 0.5, 8000, 1024);

    const std::vector<double> mag = magnitude_spectrum(x, 4096);

    REQUIRE(mag.size() == 2049);
    std::size_t best = 0;
    for (std::size_t k = 1; k < mag.size(); ++k) {
        if (mag[k] > mag[best]) {
            best = k;
        }
    }
    // 1000 Hz は 4096 点・8000 Hz でビン 512．
    CHECK(best >= 511);
    CHECK(best <= 513);
    // ハン窓の利得は 0.5：振幅 0.5 のサインのピークは 0.5 × 0.5 × 1024 / 2 = 128．
    CHECK(mag[best] == doctest::Approx(128.0).epsilon(0.02));
    // 離れたビンは十分小さい．
    CHECK(mag[100] < 0.1);
    CHECK(mag[1500] < 0.1);
}

TEST_CASE("F3: 無音は全ビン 0，窓が FFT より長い・FFT 長が不正なら例外") {
    const std::vector<float> silence(256, 0.0f);
    for (const double v : magnitude_spectrum(silence, 512)) {
        CHECK(v == 0.0);
    }

    const std::vector<float> empty;
    const auto zero = magnitude_spectrum(empty, 8);
    CHECK(zero.size() == 5);

    const std::vector<float> long_frame(1025, 0.0f);
    CHECK_THROWS_AS(magnitude_spectrum(long_frame, 1024), std::invalid_argument);
    CHECK_THROWS_AS(magnitude_spectrum(silence, 1000), std::invalid_argument);
}
