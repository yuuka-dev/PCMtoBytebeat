// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/chroma.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "distill/spectrum.hpp"

namespace w2b::distill {

namespace {

using Chroma = std::array<double, 12>;

struct StepChroma {
    Chroma chroma{};
    double energy = 0.0;  // 全帯域のエネルギー（無音の判定用）
};

StepChroma chroma_at(std::span<const float> audio, std::uint32_t rate, double center, std::size_t length) {
    const StepSpectrum spectrum = step_spectrum(audio, rate, center, length, fft_size_for(length));
    const double reference = equal_temperament_frequency(0);  // C2
    const double lowest = reference * 0.97;
    const double highest = std::min(2000.0, 0.9 * rate / 2.0);

    StepChroma result;
    for (std::size_t k = 1; k < spectrum.amplitude.size(); ++k) {
        const double power = spectrum.amplitude[k] * spectrum.amplitude[k];
        result.energy += power;
        const double frequency = static_cast<double>(k) * spectrum.bin_hz;
        if (frequency < lowest || frequency > highest) {
            continue;
        }
        const long long semitone = std::llround(12.0 * std::log2(frequency / reference));
        result.chroma[static_cast<std::size_t>(((semitone % 12) + 12) % 12)] += power;
    }
    return result;
}

double cosine(const Chroma& a, const Chroma& b) {
    double dot = 0.0;
    double aa = 0.0;
    double bb = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        dot += a[i] * b[i];
        aa += a[i] * a[i];
        bb += b[i] * b[i];
    }
    return (aa > 0.0 && bb > 0.0) ? dot / std::sqrt(aa * bb) : 0.0;
}

}  // namespace

ChromaMatch chroma_match(std::span<const float> source, const Grid& grid, const Song& song, bool loop) {
    const std::size_t song_steps = step_count(song);
    if (!(grid.tick >= 1.0) || !(grid.offset > -grid.tick)) {
        return {};
    }
    const double available = static_cast<double>(source.size()) - grid.offset;
    if (available < grid.tick) {
        return {};
    }
    std::size_t steps = static_cast<std::size_t>(available / grid.tick);
    if (!loop) {
        steps = std::min(steps, song_steps);
    }
    // 楽譜を鳴らした音（整数の tick の格子）．
    const std::vector<float> rendered = synth_audio(song, loop, static_cast<std::uint64_t>(steps) * song.tick);
    return chroma_match(source, grid, song.rate, rendered, song.tick);
}

ChromaMatch chroma_match(std::span<const float> source, const Grid& grid, std::uint32_t rate,
                         std::span<const float> rendered, std::uint32_t tick) {
    ChromaMatch result;
    if (!(grid.tick >= 1.0) || !(grid.offset > -grid.tick) || tick == 0) {
        return result;
    }
    const double available = static_cast<double>(source.size()) - grid.offset;
    if (available < grid.tick) {
        return result;
    }
    const std::size_t steps = std::min(static_cast<std::size_t>(available / grid.tick), rendered.size() / tick);

    const std::size_t source_length = static_cast<std::size_t>(std::llround(grid.tick));
    std::vector<StepChroma> original(steps);
    double loudest = 0.0;
    for (std::size_t s = 0; s < steps; ++s) {
        const double center = grid.offset + (static_cast<double>(s) + 0.5) * grid.tick;
        original[s] = chroma_at(source, rate, center, source_length);
        loudest = std::max(loudest, original[s].energy);
    }
    if (!(loudest > 0.0)) {
        return result;
    }

    const double threshold = loudest * 1e-5;  // エネルギーで -50 dB
    double sum = 0.0;
    for (std::size_t s = 0; s < steps; ++s) {
        if (original[s].energy < threshold) {
            continue;
        }
        const double center = (static_cast<double>(s) + 0.5) * tick;
        const StepChroma played = chroma_at(rendered, rate, center, tick);
        sum += cosine(original[s].chroma, played.chroma);
        ++result.steps;
    }
    if (result.steps > 0) {
        result.score = sum / static_cast<double>(result.steps);
    }
    return result;
}

}  // namespace w2b::distill
