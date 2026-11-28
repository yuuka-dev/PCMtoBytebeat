// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

#include "audio/decode.hpp"
#include "fixtures.hpp"

using w2b::decode_file;
using w2b::SourceFormat;

TEST_CASE("D1: 16bit モノラル WAV のサインを読める") {
    fx::TempDir dir;
    const auto pcm = fx::to_pcm16(fx::sine(1000.0, 0.5, 44100, 44100));
    fx::write_wav_pcm16(dir.path() / "sine.wav", pcm, 44100, 1);

    const auto a = decode_file(dir.path() / "sine.wav");

    CHECK(a.format == SourceFormat::Wav);
    CHECK(a.sample_rate == 44100);
    CHECK(a.channels == 1);
    CHECK(a.frames == 44100);
    REQUIRE(a.mono.size() == pcm.size());
    double max_err = 0.0;
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        max_err = std::max(max_err, std::abs(static_cast<double>(a.mono[i]) - pcm[i] / 32768.0));
    }
    CHECK(max_err <= 1.0 / 32768.0);
}

TEST_CASE("D2: ステレオはチャンネルの平均でモノラルになる") {
    fx::TempDir dir;
    std::vector<float> interleaved;
    for (int i = 0; i < 1000; ++i) {
        interleaved.push_back(0.5f);
        interleaved.push_back(0.25f);
    }
    fx::write_wav_f32(dir.path() / "stereo.wav", interleaved, 48000, 2);

    const auto a = decode_file(dir.path() / "stereo.wav");

    CHECK(a.sample_rate == 48000);
    CHECK(a.channels == 2);
    CHECK(a.frames == 1000);
    REQUIRE(a.mono.size() == 1000);
    for (const float v : a.mono) {
        CHECK(v == doctest::Approx(0.375));
    }
}

TEST_CASE("D3: float WAV の振幅 1 超はクリップせずそのまま返す") {
    fx::TempDir dir;
    const auto loud = fx::sine(1000.0, 1.5, 44100, 4410);
    fx::write_wav_f32(dir.path() / "loud.wav", loud, 44100, 1);

    const auto a = decode_file(dir.path() / "loud.wav");

    REQUIRE(a.mono.size() == loud.size());
    float peak = 0.0f;
    for (const float v : a.mono) {
        peak = std::max(peak, std::abs(v));
    }
    CHECK(peak > 1.4f);
}

TEST_CASE("D4: 16bit モノラル FLAC をビット一致で読める") {
    fx::TempDir dir;
    const auto pcm = fx::to_pcm16(fx::sine(440.0, 0.8, 44100, 10000));
    fx::write_flac16(dir.path() / "sine.flac", pcm, 44100);

    const auto a = decode_file(dir.path() / "sine.flac");

    CHECK(a.format == SourceFormat::Flac);
    CHECK(a.sample_rate == 44100);
    CHECK(a.channels == 1);
    REQUIRE(a.mono.size() == pcm.size());
    std::size_t mismatches = 0;
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        if (a.mono[i] != static_cast<float>(pcm[i]) / 32768.0f) {
            ++mismatches;
        }
    }
    CHECK(mismatches == 0);
}

TEST_CASE("D5: 無音フレームの MP3 を読める") {
    fx::TempDir dir;
    fx::write_silent_mp3(dir.path() / "silent.mp3", 10);

    const auto a = decode_file(dir.path() / "silent.mp3");

    CHECK(a.format == SourceFormat::Mp3);
    CHECK(a.sample_rate == 44100);
    CHECK(a.channels == 1);
    CHECK(a.mono.size() > 0);
    float peak = 0.0f;
    for (const float v : a.mono) {
        peak = std::max(peak, std::abs(v));
    }
    CHECK(peak < 1e-4f);
}

TEST_CASE("D6: 読めない入力は runtime_error になる") {
    fx::TempDir dir;

    SUBCASE("存在しないパス（メッセージにパスを含む）") {
        std::string message;
        try {
            decode_file(dir.path() / "missing.wav");
        } catch (const std::runtime_error& e) {
            message = e.what();
        }
        CHECK(message.find("missing.wav") != std::string::npos);
    }
    SUBCASE("空ファイル") {
        fx::write_bytes(dir.path() / "empty.wav", {});
        CHECK_THROWS_AS(decode_file(dir.path() / "empty.wav"), std::runtime_error);
    }
    SUBCASE("音声ではないバイト列") {
        std::vector<std::uint8_t> text;
        for (int i = 0; i < 4000; ++i) {
            text.push_back(static_cast<std::uint8_t>("this is not audio. "[i % 19]));
        }
        fx::write_bytes(dir.path() / "text.mp3", text);
        CHECK_THROWS_AS(decode_file(dir.path() / "text.mp3"), std::runtime_error);
    }
    SUBCASE("途中で切れた WAV ヘッダ") {
        const std::vector<std::uint8_t> head = {'R', 'I', 'F', 'F', 0x10, 0x00};
        fx::write_bytes(dir.path() / "broken.wav", head);
        CHECK_THROWS_AS(decode_file(dir.path() / "broken.wav"), std::runtime_error);
    }
    SUBCASE("FLAC ではない Ogg（Vorbis / Opus など）は Ogg が原因だと伝える") {
        std::vector<std::uint8_t> ogg = {'O', 'g', 'g', 'S'};
        ogg.resize(200, 0x00);
        fx::write_bytes(dir.path() / "song.ogg", ogg);
        std::string message;
        try {
            decode_file(dir.path() / "song.ogg");
        } catch (const std::runtime_error& e) {
            message = e.what();
        }
        CHECK(message.find("Ogg") != std::string::npos);
        CHECK(message.find("song.ogg") != std::string::npos);
    }
}

TEST_CASE("D7: 日本語を含むパスを読める") {
    fx::TempDir dir;
    const auto path = dir.path() / std::filesystem::path(std::u8string(u8"テスト音.wav"));
    const auto pcm = fx::to_pcm16(fx::sine(1000.0, 0.5, 8000, 800));
    fx::write_wav_pcm16(path, pcm, 8000, 1);

    const auto a = decode_file(path);

    CHECK(a.sample_rate == 8000);
    CHECK(a.mono.size() == 800);
}
