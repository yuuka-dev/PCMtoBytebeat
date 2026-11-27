// SPDX-License-Identifier: GPL-3.0-or-later
// Kaiser 窓の windowed-sinc リサンプラ．
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace w2b {

// in_rate のモノラル信号を out_rate に変換する．
// - ダウンサンプル時はアンチエイリアス LPF を兼ねる（阻止域 80 dB，阻止域端は低い方のナイキスト周波数）．
// - 出力長は ceil(入力長 * out_rate / in_rate)．端は入力をゼロ延長して計算する．
// - レートが 0 のときは std::invalid_argument．
std::vector<float> resample(std::span<const float> in, std::uint32_t in_rate, std::uint32_t out_rate);

}  // namespace w2b
