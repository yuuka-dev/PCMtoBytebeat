// SPDX-License-Identifier: GPL-3.0-or-later
// テスト用フィクスチャ．音声はすべてコードで生成する（リポジトリに音声ファイルを置かない）．
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace fx {

inline constexpr double kPi = 3.14159265358979323846;

// ---- 信号 ----
std::vector<float> sine(double freq, double amp, std::uint32_t rate, std::size_t n, double phase = 0.0);
std::vector<float> constant(float value, std::size_t n);
std::vector<float> square(double freq, double amp, std::uint32_t rate, std::size_t n);

// ---- 測定 ----
// 周波数 freq の成分の振幅（sin / cos への射影）．
double amplitude_at(std::span<const float> x, double freq, std::uint32_t rate);
double rms(std::span<const float> x);
// 負から非負へ上がる回数．
std::size_t rising_zero_crossings(std::span<const float> x);
// 両端を 10% ずつ落とした中央 80%．
std::span<const float> middle(std::span<const float> x);

// ---- 一時ディレクトリ ----
class TempDir {
public:
    TempDir();
    ~TempDir();
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

// ---- ファイル生成 ----
std::vector<std::int16_t> to_pcm16(std::span<const float> x);
void write_bytes(const std::filesystem::path& path, std::span<const std::uint8_t> bytes);
// interleaved はチャンネル順に並べたサンプル列．
void write_wav_pcm16(const std::filesystem::path& path, std::span<const std::int16_t> interleaved,
                     std::uint32_t rate, std::uint16_t channels);
void write_wav_f32(const std::filesystem::path& path, std::span<const float> interleaved,
                   std::uint32_t rate, std::uint16_t channels);
// 16bit モノラルの FLAC（verbatim サブフレームのみの最小エンコーダ）．
void write_flac16(const std::filesystem::path& path, std::span<const std::int16_t> mono, std::uint32_t rate);
// 無音の MPEG-1 Layer III フレーム（44100 Hz，モノラル，128 kbps）を frames 個並べた MP3．
void write_silent_mp3(const std::filesystem::path& path, int frames);

// ---- 式テキストの検査 ----
// 式の中で最初に現れる文字列リテラルの中身（引用符の内側，エスケープは解かない）．
std::string first_literal(const std::string& expr);
// JS の規則でエスケープを解く．
std::string unescape_js(const std::string& literal);
// C の規則で解く：先にトライグラフを置換し（翻訳フェーズ 1），そのあとエスケープを解く．
std::string unescape_c(const std::string& literal);

}  // namespace fx
