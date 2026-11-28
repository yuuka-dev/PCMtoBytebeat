// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "distill/tempo.hpp"
#include "fixtures.hpp"

using namespace w2b::distill;

namespace {

// 拍ごとに 80 ms の音（440 Hz），拍の裏（8 分）に 40 ms の弱い音（880 Hz）を置いた信号．
// 最初の拍は first サンプル目．
std::vector<float> beat_track(double bpm, double first, double seconds, std::uint32_t rate = 8000) {
    const std::size_t n = static_cast<std::size_t>(seconds * rate);
    std::vector<float> out(n, 0.0f);
    const double beat = 60.0 / bpm * rate;
    const auto burst = [&](double start, double length, double freq, double amp) {
        const std::size_t begin = static_cast<std::size_t>(std::llround(start));
        const std::size_t count = static_cast<std::size_t>(length * rate);
        for (std::size_t i = 0; i < count && begin + i < n; ++i) {
            out[begin + i] += static_cast<float>(amp * std::sin(2.0 * fx::kPi * freq * static_cast<double>(i) / rate));
        }
    };
    for (double position = first; position < static_cast<double>(n); position += beat) {
        burst(position, 0.080, 440.0, 0.5);
        burst(position + beat / 2.0, 0.040, 880.0, 0.2);
    }
    return out;
}

// 格子の位置のずれ（1 ステップの周期で折り返した距離）．
double offset_error(const Grid& grid, double expected) {
    const double d = std::fmod(std::abs(grid.offset - expected), grid.tick);
    return std::min(d, grid.tick - d);
}

}  // namespace

TEST_CASE("TP1: 拍のはっきりした信号からテンポと位置を推定する") {
    for (const double bpm : {128.0, 97.3}) {
        CAPTURE(bpm);
        const auto audio = beat_track(bpm, 300.0, 30.0);

        const Tempo tempo = estimate_tempo(audio, 8000, std::nullopt);

        CHECK(tempo.estimated);
        CHECK(tempo.bpm == doctest::Approx(bpm).epsilon(0.05 / bpm));
        CHECK(tempo.grid.tick == doctest::Approx(8000.0 * 60.0 / (tempo.bpm * 4.0)));
        CHECK(tempo.grid.offset >= -tempo.grid.tick / 2.0);
        CHECK(tempo.grid.offset < tempo.grid.tick / 2.0);
        // 音の立ち上がり（300 サンプル目 + 拍の整数倍）がステップの境目に来る．
        CAPTURE(tempo.grid.offset);
        CAPTURE(tempo.grid.tick);
        CHECK(offset_error(tempo.grid, 300.0) < 80.0);
    }
}

TEST_CASE("TP2: テンポを与えたら，その値のまま位置だけを求める") {
    const auto audio = beat_track(110.0, 700.0, 20.0);

    const Tempo tempo = estimate_tempo(audio, 8000, 110.0);

    CHECK_FALSE(tempo.estimated);
    CHECK(tempo.bpm == 110.0);
    CHECK(tempo.grid.tick == doctest::Approx(8000.0 * 60.0 / 440.0));
    CAPTURE(tempo.grid.offset);
    CAPTURE(tempo.grid.tick);
    CHECK(offset_error(tempo.grid, 700.0) < 80.0);
}

TEST_CASE("TP2: ほかのサンプルレートでも位置が合う") {
    const auto audio = beat_track(120.0, 2000.0, 20.0, 22050);

    const Tempo tempo = estimate_tempo(audio, 22050, std::nullopt);

    CHECK(tempo.bpm == doctest::Approx(120.0).epsilon(0.001));
    CAPTURE(tempo.grid.offset);
    CAPTURE(tempo.grid.tick);
    CHECK(offset_error(tempo.grid, 2000.0) < 220.0);  // 10 ms
}

TEST_CASE("TP2: 先頭から始まる曲では，最初のステップは入力の先頭（の近く）になる") {
    // 境目が「tick の少し手前」と推定されても，最初の 1 ステップを捨てない．
    const auto audio = beat_track(120.0, 0.0, 20.0);

    const Tempo tempo = estimate_tempo(audio, 8000, 120.0);

    CHECK(std::abs(tempo.grid.offset) < 80.0);
}

TEST_CASE("TP3: 無音・短すぎる入力・不正なテンポは例外") {
    const std::vector<float> silence(16000, 0.0f);
    CHECK_THROWS_AS(estimate_tempo(silence, 8000, std::nullopt), std::runtime_error);
    CHECK_THROWS_AS(estimate_tempo(silence, 8000, 120.0), std::runtime_error);

    const auto short_audio = beat_track(120.0, 0.0, 0.9);
    CHECK_THROWS_AS(estimate_tempo(short_audio, 8000, std::nullopt), std::runtime_error);

    const auto audio = beat_track(120.0, 0.0, 5.0);
    CHECK_THROWS_AS(estimate_tempo(audio, 8000, 0.0), std::runtime_error);
    CHECK_THROWS_AS(estimate_tempo(audio, 8000, -10.0), std::runtime_error);
    CHECK_THROWS_AS(estimate_tempo(audio, 8000, std::nan("")), std::runtime_error);

    // メッセージは 1 行．
    try {
        estimate_tempo(silence, 8000, std::nullopt);
        FAIL("no exception");
    } catch (const std::runtime_error& e) {
        CHECK(std::string(e.what()).find('\n') == std::string::npos);
        CHECK(std::string(e.what()).size() > 0);
    }
}
