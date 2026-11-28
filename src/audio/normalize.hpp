// SPDX-License-Identifier: GPL-3.0-or-later
// 量子化の前に音量を合わせる（ピーク正規化）．
#pragma once

#include <span>

namespace w2b {

// ピーク（絶対値の最大）が 1.0 になるよう，全体に同じ倍率を掛ける．掛けた倍率を返す．
// - 空や無音（ピーク 0）のときは何もせず 1.0 を返す．
// - NaN と ±inf はピークの計算から除く（値そのものは変えずに倍率だけ掛ける）．
double normalize_peak(std::span<float> samples);

}  // namespace w2b
