// SPDX-License-Identifier: GPL-3.0-or-later
// 基数 2 の FFT（自前実装）と，ハン窓をかけた振幅スペクトル．
#pragma once

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace w2b {

// その場で離散フーリエ変換する（X[k] = Σ x[n]·exp(-2πi·kn/N)．正規化はしない）．
// 長さが 2 のべき（1 以上）でなければ std::invalid_argument．
void fft(std::span<std::complex<double>> data);

// frame にハン窓をかけ，fft_size まで 0 を詰めて変換し，振幅 |X[k]|（k = 0..fft_size/2）を返す．
// fft_size が 2 のべきでない，frame が fft_size より長い場合は std::invalid_argument．
std::vector<double> magnitude_spectrum(std::span<const float> frame, std::size_t fft_size);

}  // namespace w2b
