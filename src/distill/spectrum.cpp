// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/spectrum.hpp"

#include <cmath>

#include "audio/fft.hpp"

namespace w2b::distill {

StepSpectrum step_spectrum(std::span<const float> audio, std::uint32_t rate, double center, std::size_t length,
                           std::size_t fft_size) {
    std::vector<float> frame(length, 0.0f);
    const long long start = std::llround(center - static_cast<double>(length) / 2.0);
    for (std::size_t i = 0; i < length; ++i) {
        const long long position = start + static_cast<long long>(i);
        if (position >= 0 && position < static_cast<long long>(audio.size())) {
            frame[i] = audio[static_cast<std::size_t>(position)];
        }
    }

    StepSpectrum spectrum;
    spectrum.amplitude = magnitude_spectrum(frame, fft_size);
    // ハン窓の和は length / 2．振幅 a のサイン波のピークは a·length/4 になるので，4/length を掛ける．
    const double scale = (length == 0) ? 0.0 : 4.0 / static_cast<double>(length);
    for (double& v : spectrum.amplitude) {
        v *= scale;
    }
    spectrum.bin_hz = static_cast<double>(rate) / static_cast<double>(fft_size);
    spectrum.lobe_bins = (length == 0) ? 0.0 : 2.0 * static_cast<double>(fft_size) / static_cast<double>(length);
    return spectrum;
}

std::size_t fft_size_for(std::size_t length) {
    std::size_t size = 2;
    while (size < 2 * length) {
        size *= 2;
    }
    return size;
}

}  // namespace w2b::distill
