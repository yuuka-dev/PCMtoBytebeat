// SPDX-License-Identifier: GPL-3.0-or-later
// ステップ 1 つ分の振幅スペクトル（採譜とクロマで共用する）．
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace w2b::distill {

struct StepSpectrum {
    std::vector<double> amplitude;  // ビンごとの振幅（振幅 a のサイン波のピークが a になるよう正規化）
    double bin_hz = 0.0;            // ビン 1 つの周波数幅
    double lobe_bins = 0.0;         // ハン窓の主ローブの半分の幅（ビン数）
};

// center（サンプル．小数可）を中心に length サンプルを切り出し（範囲外は 0），ハン窓をかけて変換する．
StepSpectrum step_spectrum(std::span<const float> audio, std::uint32_t rate, double center, std::size_t length,
                           std::size_t fft_size);

// 長さ length の窓に使う FFT 長：length の 2 倍以上の 2 のべき．
std::size_t fft_size_for(std::size_t length);

}  // namespace w2b::distill
