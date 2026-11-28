// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/fft.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace w2b {

namespace {

constexpr double kPi = 3.14159265358979323846;

bool is_power_of_two(std::size_t n) {
    return n != 0 && (n & (n - 1)) == 0;
}

}  // namespace

void fft(std::span<std::complex<double>> data) {
    const std::size_t n = data.size();
    if (!is_power_of_two(n)) {
        throw std::invalid_argument("fft: length must be a power of two");
    }

    // ビット反転の並べ替え．
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(data[i], data[j]);
        }
    }

    // Cooley-Tukey のバタフライ．回転因子は段ごとに三角関数から直接求める（掛け合わせで誤差をためない）．
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const std::size_t half = len / 2;
        const double step = -2.0 * kPi / static_cast<double>(len);
        for (std::size_t k = 0; k < half; ++k) {
            const double angle = step * static_cast<double>(k);
            const std::complex<double> w(std::cos(angle), std::sin(angle));
            for (std::size_t start = 0; start < n; start += len) {
                const std::complex<double> u = data[start + k];
                const std::complex<double> v = data[start + k + half] * w;
                data[start + k] = u + v;
                data[start + k + half] = u - v;
            }
        }
    }
}

std::vector<double> magnitude_spectrum(std::span<const float> frame, std::size_t fft_size) {
    if (!is_power_of_two(fft_size)) {
        throw std::invalid_argument("magnitude_spectrum: fft_size must be a power of two");
    }
    if (frame.size() > fft_size) {
        throw std::invalid_argument("magnitude_spectrum: the frame is longer than fft_size");
    }

    std::vector<std::complex<double>> buffer(fft_size, 0.0);
    const std::size_t n = frame.size();
    for (std::size_t i = 0; i < n; ++i) {
        // 周期的なハン窓（両端が 0 と「ほぼ 0」．フレームを並べたときに重なりが滑らか）．
        const double window = 0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i) / static_cast<double>(n));
        buffer[i] = static_cast<double>(frame[i]) * window;
    }
    fft(buffer);

    std::vector<double> magnitude(fft_size / 2 + 1);
    for (std::size_t k = 0; k < magnitude.size(); ++k) {
        magnitude[k] = std::abs(buffer[k]);
    }
    return magnitude;
}

}  // namespace w2b
