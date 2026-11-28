// SPDX-License-Identifier: GPL-3.0-or-later
// 音声ファイル（WAV / FLAC / MP3）を float モノラルに読み込む．
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace w2b {

enum class SourceFormat { Wav, Flac, Mp3 };

// 表示用の形式名（"wav" / "flac" / "mp3"）．
const char* format_name(SourceFormat format);

struct DecodedAudio {
    std::vector<float> mono;        // チャンネルを平均したモノラル．クリップはしない
    std::uint32_t sample_rate = 0;  // 元のサンプルレート
    std::uint32_t channels = 0;     // 元のチャンネル数
    std::uint64_t frames = 0;       // 元のフレーム数（mono.size() と同じ）
    SourceFormat format = SourceFormat::Wav;
};

// メッセージ表示用にパスを UTF-8 の文字列にする．
std::string to_utf8(const std::filesystem::path& path);

// 形式は拡張子ではなく先頭バイトで判定する．
// 開けない・読めない・音声が空のときは std::runtime_error．
DecodedAudio decode_file(const std::filesystem::path& path);

}  // namespace w2b
