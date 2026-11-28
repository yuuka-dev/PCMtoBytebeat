// SPDX-License-Identifier: GPL-3.0-or-later
// WAV の書き出し．
#pragma once

#include <cstdint>
#include <filesystem>
#include <span>

namespace w2b {

// 8bit 符号なし PCM・モノラルの WAV を書く（128 が無音．Bytebeat の出力バイトをそのまま入れられる）．
// 開けない・書けない・4 GiB に収まらないときは std::runtime_error（メッセージにパスを含む）．
void write_wav_u8(const std::filesystem::path& path, std::span<const std::uint8_t> samples,
                  std::uint32_t sample_rate);

}  // namespace w2b
