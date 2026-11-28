// SPDX-License-Identifier: GPL-3.0-or-later
// 参照信号との比較（SNR）．
#pragma once

#include <cstddef>
#include <limits>
#include <span>

namespace w2b {

struct Comparison {
    // 10·log10( Σ(x - x̄)² / Σ(x - gain·y - offset)² )．x が参照，y が比べる信号．
    // 誤差が 0 なら +inf．参照が無音か定数，または比べるサンプルが無ければ NaN．
    double snr_db = std::numeric_limits<double>::quiet_NaN();
    double gain = 0.0;      // 最小二乗で合わせた倍率．y が定数なら 0
    double offset = 0.0;    // 同じく直流分
    std::size_t count = 0;  // 比べたサンプル数
};

// test を「gain 倍して offset を足す」形で reference に最もよく合わせ，残った誤差から SNR を出す．
// 音量や直流のずれは誤差に数えない（6bit の式は振幅が 124/128 倍になる，など）．
// 長さが違えば短いほうに合わせる．どちらかが有限でないサンプルは飛ばす．時間ずれは探さない．
Comparison compare(std::span<const float> reference, std::span<const float> test);

}  // namespace w2b
