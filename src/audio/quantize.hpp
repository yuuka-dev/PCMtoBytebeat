// SPDX-License-Identifier: GPL-3.0-or-later
// float（-1〜1）を 6bit / 8bit のコードに量子化する．
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace w2b {

enum class Dither { None, Tpdf };

// bits は 6 か 8（それ以外は std::invalid_argument）．
//   6bit：code = clamp(floor(x * 31  + d + 0.5) + 32,  0, 63)
//   8bit：code = clamp(floor(x * 127 + d + 0.5) + 128, 0, 255)
// d はディザ．None なら 0，Tpdf なら ±1 LSB の三角分布（固定シードなので結果は毎回同じ）．
// NaN は中点（無音）にする．
std::vector<std::uint8_t> quantize(std::span<const float> in, int bits, Dither dither);

// コードが表す値（quantize の逆．ディザなしで往復する）．
float dequantize(std::uint8_t code, int bits);

// プレイヤーが鳴らす 0〜255 の値．6bit は code<<2，8bit は code．無音はどちらも 128．
std::uint8_t output_byte_of(std::uint8_t code, int bits);

}  // namespace w2b
