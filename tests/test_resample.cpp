// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "audio/resample.hpp"
#include "fixtures.hpp"

using w2b::resample;

namespace {

double gain_db(double out_amp, double in_amp) {
    return 20.0 * std::log10(out_amp / in_amp);
}

// 中央 80% で測った，周波数 freq の成分のゲイン（dB）．
double tone_gain_db(const std::vector<float>& out, double freq, std::uint32_t rate, double in_amp) {
    return gain_db(fx::amplitude_at(fx::middle(out), freq, rate), in_amp);
}

}  // namespace

TEST_CASE("R1: 1 kHz サインは 44100 → 8000 で周波数と振幅を保つ") {
    const auto in = fx::sine(1000.0, 0.5, 44100, 44100, 0.1);

    const auto out = resample(in, 44100, 8000);

    REQUIRE(out.size() == 8000);
    CHECK(std::abs(tone_gain_db(out, 1000.0, 8000, 0.5)) <= 0.1);
    // 中央 80% は 0.8 秒 → 1 kHz なら上向きゼロ交差は 800 回
    const auto crossings = fx::rising_zero_crossings(fx::middle(out));
    CHECK(crossings >= 799);
    CHECK(crossings <= 801);
}

TEST_CASE("R2: 5 kHz サインは 8000 Hz 化で 70 dB 以上減衰する") {
    const auto in = fx::sine(5000.0, 0.5, 44100, 44100, 0.1);

    const auto out = resample(in, 44100, 8000);

    REQUIRE(out.size() == 8000);
    const double in_rms = 0.5 / std::sqrt(2.0);
    CHECK(gain_db(fx::rms(fx::middle(out)), in_rms) <= -70.0);
}

TEST_CASE("R3: 通過域の端寄り（3 kHz）も振幅を保つ") {
    const auto in = fx::sine(3000.0, 0.5, 44100, 44100, 0.1);

    const auto out = resample(in, 44100, 8000);

    CHECK(std::abs(tone_gain_db(out, 3000.0, 8000, 0.5)) <= 0.1);
}

TEST_CASE("R4: DC はゲイン 1 で通る") {
    const auto out = resample(fx::constant(0.25f, 44100), 44100, 8000);

    REQUIRE(out.size() == 8000);
    double max_err = 0.0;
    for (const float v : fx::middle(out)) {
        max_err = std::max(max_err, std::abs(static_cast<double>(v) - 0.25));
    }
    CHECK(max_err <= 1e-5);
}

TEST_CASE("R5: 無音は無音のまま") {
    const auto out = resample(fx::constant(0.0f, 44100), 44100, 8000);

    REQUIRE(out.size() == 8000);
    std::size_t nonzero = 0;
    for (const float v : out) {
        nonzero += (v != 0.0f) ? 1 : 0;
    }
    CHECK(nonzero == 0);
}

TEST_CASE("R6: 同じレートなら入力をそのまま返す") {
    const auto in = fx::sine(440.0, 0.7, 8000, 1234, 0.3);

    const auto out = resample(in, 8000, 8000);

    CHECK(out == in);
}

TEST_CASE("R7: アップサンプル（4000 → 8000）でも振幅を保つ") {
    const auto in = fx::sine(1000.0, 0.5, 4000, 4000, 0.1);

    const auto out = resample(in, 4000, 8000);

    REQUIRE(out.size() == 8000);
    CHECK(std::abs(tone_gain_db(out, 1000.0, 8000, 0.5)) <= 0.1);
}

TEST_CASE("R8: ほかのレート比でも 1 kHz の振幅を保つ") {
    SUBCASE("48000 → 8000（整数比）") {
        const auto out = resample(fx::sine(1000.0, 0.5, 48000, 48000, 0.1), 48000, 8000);
        REQUIRE(out.size() == 8000);
        CHECK(std::abs(tone_gain_db(out, 1000.0, 8000, 0.5)) <= 0.1);
    }
    SUBCASE("22050 → 8000（160 / 441）") {
        const auto out = resample(fx::sine(1000.0, 0.5, 22050, 22050, 0.1), 22050, 8000);
        REQUIRE(out.size() == 8000);
        CHECK(std::abs(tone_gain_db(out, 1000.0, 8000, 0.5)) <= 0.1);
    }
    SUBCASE("44100 → 11025（出力長は切り上げ）") {
        const auto out = resample(fx::sine(1000.0, 0.5, 44100, 44101, 0.1), 44100, 11025);
        CHECK(out.size() == 11026);
    }
}

TEST_CASE("R9: 空の入力は空を返し，レート 0 は拒否する") {
    CHECK(resample(std::vector<float>{}, 44100, 8000).empty());
    CHECK_THROWS_AS(resample(fx::constant(0.0f, 10), 0, 8000), std::invalid_argument);
    CHECK_THROWS_AS(resample(fx::constant(0.0f, 10), 44100, 0), std::invalid_argument);
}
