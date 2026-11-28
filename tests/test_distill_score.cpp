// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "audio/fft.hpp"
#include "distill/score.hpp"

using namespace w2b::distill;

namespace {

// 全トラックが休符の楽譜．
Song empty_song(std::size_t steps, std::uint32_t tick, std::uint32_t rate = 8000) {
    Song song;
    song.rate = rate;
    song.tick = tick;
    for (auto& track : song.pitched) {
        track.assign(steps, Step{});
    }
    song.noise.assign(steps, 0);
    return song;
}

double cents(double actual, double ideal) {
    return 1200.0 * std::log2(actual / ideal);
}

std::size_t peak_bin(const std::vector<double>& mag) {
    std::size_t best = 1;
    for (std::size_t k = 1; k < mag.size(); ++k) {
        if (mag[k] > mag[best]) {
            best = k;
        }
    }
    return best;
}

}  // namespace

TEST_CASE("SC1: 8000 Hz の音程テーブル") {
    const Tuning tuning = make_tuning(8000);

    CHECK(tuning.cycle_bits == 13);
    const std::array<std::uint8_t, 12> expected = {67, 71, 75, 80, 84, 89, 95, 100, 106, 113, 119, 126};
    CHECK(tuning.increments == expected);

    // 音 0 は C2，音 33 は A4（440 Hz）．
    CHECK(equal_temperament_frequency(0) == doctest::Approx(65.4064).epsilon(1e-5));
    CHECK(equal_temperament_frequency(33) == doctest::Approx(440.0).epsilon(1e-9));
    CHECK(note_frequency(tuning, 8000, 0) == doctest::Approx(67.0 * 8000.0 / 8192.0));
    CHECK(note_frequency(tuning, 8000, 33) == doctest::Approx(113.0 * 4.0 * 8000.0 / 8192.0));

    for (int note = 0; note < kNoteCount; ++note) {
        CAPTURE(note);
        CHECK(std::abs(cents(note_frequency(tuning, 8000, note), equal_temperament_frequency(note))) < 10.0);
    }
}

TEST_CASE("SC2: ほかのサンプルレートでも，増分は印字可能で音程のずれは 30 セント以内") {
    for (const std::uint32_t rate : {4000u, 11025u, 22050u, 44100u, 48000u}) {
        CAPTURE(rate);
        const Tuning tuning = make_tuning(rate);
        CHECK(tuning.cycle_bits >= 6);
        CHECK(tuning.cycle_bits <= 15);
        for (const std::uint8_t inc : tuning.increments) {
            CHECK(inc >= 34);
            CHECK(inc <= 126);
        }
        for (int note = 0; note < kNoteCount; ++note) {
            CAPTURE(note);
            CHECK(std::abs(cents(note_frequency(tuning, rate, note), equal_temperament_frequency(note))) < 30.0);
        }
        // いちばん高い音もナイキスト周波数より下．
        CHECK(note_frequency(tuning, rate, kNoteCount - 1) < rate / 2.0);
    }
}

TEST_CASE("SC2: 範囲外のサンプルレートは例外") {
    CHECK_THROWS_AS(make_tuning(3999), std::invalid_argument);
    CHECK_THROWS_AS(make_tuning(48001), std::invalid_argument);
    CHECK_THROWS_AS(make_tuning(0), std::invalid_argument);
}

TEST_CASE("SC3: 全チャンネル無音なら 128") {
    const Song song = empty_song(4, 100);
    const ReferenceSynth synth(song);

    CHECK(synth.total_samples() == 400);
    for (std::uint64_t t = 0; t < 400; ++t) {
        CHECK(synth.byte(t, false) == 128);
    }
}

TEST_CASE("SC3: Ch0 だけ鳴らすと 2 値の矩形波になり，周期が音程と合う") {
    Song song = empty_song(8, 1000);
    for (auto& step : song.pitched[0]) {
        step = Step{33, 3};  // A4
    }
    const ReferenceSynth synth(song);

    std::set<int> values;
    int rising = 0;
    int prev = synth.byte(0, false);
    for (std::uint64_t t = 0; t < 8000; ++t) {
        const int v = synth.byte(t, false);
        values.insert(v);
        if (prev < 128 && v > 128) {
            ++rising;
        }
        prev = v;
    }

    CHECK(values == std::set<int>{128 - 3 * kSquareGain0, 128 + 3 * kSquareGain0});
    const double freq = note_frequency(make_tuning(8000), 8000, 33);  // 約 441.4 Hz
    CHECK(rising >= static_cast<int>(freq) - 1);
    CHECK(rising <= static_cast<int>(freq) + 1);
}

TEST_CASE("SC3: チャンネルごとの振幅と音量") {
    // Ch1 は ±9 × 音量，ノイズは ±6 × 音量．
    for (int level = 1; level < kLevelCount; ++level) {
        CAPTURE(level);
        Song song = empty_song(2, 500);
        song.pitched[1][0] = Step{20, static_cast<std::uint8_t>(level)};
        song.noise[1] = static_cast<std::uint8_t>(level);
        const ReferenceSynth synth(song);

        std::set<int> first;
        std::set<int> second;
        for (std::uint64_t t = 0; t < 500; ++t) {
            first.insert(synth.byte(t, false));
            second.insert(synth.byte(t + 500, false));
        }
        CHECK(first == std::set<int>{128 - level * kSquareGain1, 128 + level * kSquareGain1});
        CHECK(second == std::set<int>{128 - level * kNoiseGain, 128 + level * kNoiseGain});
    }
}

TEST_CASE("SC3: 1 回再生は最後の後が 128，ループは先頭のステップに戻る") {
    Song song = empty_song(3, 200);
    song.pitched[0][0] = Step{40, 2};  // 先頭のステップだけ鳴る
    const ReferenceSynth synth(song);

    for (std::uint64_t t = 600; t < 1300; ++t) {
        CHECK(synth.byte(t, false) == 128);
    }
    // ループ：t = 600..799 は 2 周目の先頭ステップ（鳴る），800..1199 は休符．
    for (std::uint64_t t = 600; t < 800; ++t) {
        CHECK(synth.byte(t, true) != 128);
    }
    for (std::uint64_t t = 800; t < 1200; ++t) {
        CHECK(synth.byte(t, true) == 128);
    }
    // 近道の関数も同じ値．
    CHECK(synth_byte(song, 650, true) == synth.byte(650, true));
    CHECK(synth_byte(song, 650, false) == 128);
}

TEST_CASE("SC4: 全チャンネル最大音量でも 2〜254 に収まる") {
    Song song = empty_song(kNoteCount, 300);
    for (int i = 0; i < kNoteCount; ++i) {
        const auto s = static_cast<std::size_t>(i);
        song.pitched[0][s] = Step{static_cast<std::uint8_t>(i), 3};
        song.pitched[1][s] = Step{static_cast<std::uint8_t>((i * 7 + 5) % kNoteCount), 3};
        song.pitched[2][s] = Step{static_cast<std::uint8_t>((i * 11 + 3) % 24), 3};
        song.noise[s] = 3;
    }
    const ReferenceSynth synth(song);

    int lowest = 255;
    int highest = 0;
    for (std::uint64_t t = 0; t < synth.total_samples(); ++t) {
        const int v = synth.byte(t, false);
        lowest = std::min(lowest, v);
        highest = std::max(highest, v);
    }
    CHECK(lowest >= 2);
    CHECK(highest <= 254);
    // 実際に大きく振れている（ミキサーが働いている）．
    CHECK(lowest < 128 - 80);
    CHECK(highest > 128 + 80);
}

TEST_CASE("SC5: Ch2（三角波）の基音が音程の周波数に立つ") {
    for (const int note : {0, 9, 23}) {
        CAPTURE(note);
        Song song = empty_song(8, 1000);
        for (auto& step : song.pitched[2]) {
            step = Step{static_cast<std::uint8_t>(note), 3};
        }
        const std::vector<float> audio = synth_audio(song, false, 4096);
        REQUIRE(audio.size() == 4096);

        const std::vector<double> mag = w2b::magnitude_spectrum(audio, 4096);
        const double freq = note_frequency(make_tuning(8000), 8000, note);
        const double expected_bin = freq * 4096.0 / 8000.0;
        CHECK(std::abs(static_cast<double>(peak_bin(mag)) - expected_bin) <= 1.0);
    }
}

TEST_CASE("SC5: synth_audio は (バイト - 128) / 128") {
    Song song = empty_song(2, 100);
    song.pitched[0][1] = Step{30, 1};
    const ReferenceSynth synth(song);

    const std::vector<float> audio = synth_audio(song, false, 250);

    REQUIRE(audio.size() == 250);
    for (std::uint64_t t = 0; t < 250; ++t) {
        CHECK(audio[static_cast<std::size_t>(t)] ==
              doctest::Approx((static_cast<double>(synth.byte(t, false)) - 128.0) / 128.0));
    }
}

TEST_CASE("SC6: 三角波テーブルとノイズテーブルの形") {
    const std::string wave = triangle_table();
    REQUIRE(wave.size() == static_cast<std::size_t>(kWaveSize));
    int lowest = 255;
    int highest = 0;
    for (const char ch : wave) {
        const int v = static_cast<unsigned char>(ch) - kWaveBias;
        lowest = std::min(lowest, v);
        highest = std::max(highest, v);
    }
    CHECK(lowest == -kTriangleAmplitude);
    CHECK(highest == kTriangleAmplitude);
    // 前半は上がり，後半は下がる．
    for (std::size_t i = 1; i <= 32; ++i) {
        CHECK(wave[i] >= wave[i - 1]);
    }
    for (std::size_t i = 33; i < 64; ++i) {
        CHECK(wave[i] <= wave[i - 1]);
    }

    const std::string noise = noise_table();
    REQUIRE(noise.size() == static_cast<std::size_t>(kNoiseChars));
    for (const char ch : noise) {
        const int v = static_cast<unsigned char>(ch) - kValueBase;
        CHECK(v >= 0);
        CHECK(v <= 63);
    }
    // noise_bit はテーブルのビットを下位から順に引く．周期は kNoisePeriod．
    for (std::uint64_t t = 0; t < static_cast<std::uint64_t>(kNoisePeriod); ++t) {
        const int v = static_cast<unsigned char>(noise[static_cast<std::size_t>(t / 6)]) - kValueBase;
        CHECK(noise_bit(t) == ((v >> (t % 6)) & 1));
        CHECK(noise_bit(t + static_cast<std::uint64_t>(kNoisePeriod)) == noise_bit(t));
    }
}

TEST_CASE("SY5: ノイズは偏りがなく，どの区間も雑音らしいスペクトルを持つ") {
    // 平均が 0.5 ± 0.05．
    int ones = 0;
    for (std::uint64_t t = 0; t < static_cast<std::uint64_t>(kNoisePeriod); ++t) {
        ones += noise_bit(t);
    }
    const double mean = static_cast<double>(ones) / kNoisePeriod;
    CHECK(mean > 0.45);
    CHECK(mean < 0.55);

    // 256 サンプルの窓（128 ずつずらす．周期をまたぐ窓も含む）すべてで，
    // スペクトル平坦度（パワーの幾何平均 ÷ 算術平均）が 0.3 以上．白色雑音は約 0.56，純音は 0 に近い．
    for (std::uint64_t start = 0; start < static_cast<std::uint64_t>(kNoisePeriod); start += 128) {
        CAPTURE(start);
        std::vector<float> frame(256);
        for (std::size_t i = 0; i < frame.size(); ++i) {
            frame[i] = static_cast<float>(noise_bit(start + i) * 2 - 1);
        }
        const std::vector<double> mag = w2b::magnitude_spectrum(frame, 256);
        double log_sum = 0.0;
        double sum = 0.0;
        const std::size_t bins = 127;  // k = 1..127（直流とナイキストを除く）
        for (std::size_t k = 1; k <= bins; ++k) {
            const double power = mag[k] * mag[k] + 1e-12;
            log_sum += std::log(power);
            sum += power;
        }
        const double flatness = std::exp(log_sum / static_cast<double>(bins)) / (sum / static_cast<double>(bins));
        CHECK(flatness >= 0.3);
    }
}

TEST_CASE("SC7: 壊れた楽譜は例外") {
    const Song good = empty_song(4, 100);
    CHECK(step_count(good) == 4);

    {
        Song song = good;
        song.tick = 0;
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    {
        Song song = good;
        song.rate = 100;
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    {
        Song song = empty_song(0, 100);
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    {
        Song song = good;
        song.pitched[1].pop_back();
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    {
        Song song = good;
        song.noise.push_back(0);
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    {
        Song song = good;
        song.pitched[0][1] = Step{60, 1};
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    {
        Song song = good;
        song.pitched[2][1] = Step{10, 4};
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    {
        Song song = good;
        song.pitched[2][1] = Step{10, 0};  // 休符なのに音程が入っている
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    {
        Song song = good;
        song.noise[0] = 4;
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    {
        Song song = empty_song(3, 1u << 30);  // tick × ステップ数が 2^31 以上
        CHECK_THROWS_AS(step_count(song), std::invalid_argument);
    }
    const Song broken;
    CHECK_THROWS_AS(ReferenceSynth{broken}, std::invalid_argument);
}
