// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/score.hpp"

#include <cmath>
#include <stdexcept>

namespace w2b::distill {

namespace {

constexpr std::uint64_t kMaxTotalSamples = 2147483647ULL;  // t の保証範囲（2^31 未満）

}  // namespace

double equal_temperament_frequency(int note) {
    // 音 33 が A4（440 Hz）．
    return 440.0 * std::pow(2.0, (static_cast<double>(note) - 33.0) / 12.0);
}

Tuning make_tuning(std::uint32_t rate) {
    if (rate < kMinRate || rate > kMaxRate) {
        throw std::invalid_argument("distill: the sample rate must be between 4000 and 48000 Hz");
    }
    // いちばん下のオクターブ（音 0〜11）の増分 = 周波数 × 2^K / rate．
    // 12 個すべてが 126 以下（印字可能 ASCII）に収まる最大の K を選ぶ．値が大きいほど音程が細かく刻める．
    const auto increment = [rate](int note, int bits) {
        return std::lround(equal_temperament_frequency(note) * std::ldexp(1.0, bits) / static_cast<double>(rate));
    };
    int bits = 1;
    while (increment(11, bits + 1) <= 126) {
        ++bits;
    }

    Tuning tuning;
    tuning.cycle_bits = bits;
    for (int note = 0; note < 12; ++note) {
        tuning.increments[static_cast<std::size_t>(note)] = static_cast<std::uint8_t>(increment(note, bits));
    }
    return tuning;
}

double note_frequency(const Tuning& tuning, std::uint32_t rate, int note) {
    if (note < 0 || note >= kNoteCount) {
        throw std::invalid_argument("distill: note is out of range");
    }
    const double increment = static_cast<double>(tuning.increments[static_cast<std::size_t>(note % 12)]);
    return std::ldexp(increment, note / 12 - tuning.cycle_bits) * static_cast<double>(rate);
}

std::string triangle_table() {
    // 位相 0 で谷（-15），32 で山（+15）．後半は前半の折り返し．
    std::string table(static_cast<std::size_t>(kWaveSize), '\0');
    for (int i = 0; i < kWaveSize; ++i) {
        const int rising = (i <= kWaveSize / 2) ? i : kWaveSize - i;  // 0..32
        const int value = -kTriangleAmplitude + (2 * kTriangleAmplitude * rising + kWaveSize / 4) / (kWaveSize / 2);
        table[static_cast<std::size_t>(i)] = static_cast<char>(value + kWaveBias);
    }
    return table;
}

std::string noise_table() {
    // 線形合同法（固定シード）の上位 6 ビット．処理系によらず同じ列になる．
    std::string table(static_cast<std::size_t>(kNoiseChars), '\0');
    std::uint32_t state = 0x2545F491u;
    for (char& ch : table) {
        state = state * 1664525u + 1013904223u;
        ch = static_cast<char>(kValueBase + static_cast<int>(state >> 26));
    }
    return table;
}

int noise_bit(std::uint64_t t) {
    static const std::string table = noise_table();
    const std::uint64_t position = t % static_cast<std::uint64_t>(kNoisePeriod);
    const int value = static_cast<unsigned char>(table[static_cast<std::size_t>(position / kNoiseBitsPerChar)]) -
                      kValueBase;
    return (value >> static_cast<int>(position % kNoiseBitsPerChar)) & 1;
}

std::size_t step_count(const Song& song) {
    if (song.rate < kMinRate || song.rate > kMaxRate) {
        throw std::invalid_argument("distill: the sample rate must be between 4000 and 48000 Hz");
    }
    if (song.tick == 0) {
        throw std::invalid_argument("distill: the step length must be at least 1 sample");
    }
    const std::size_t steps = song.noise.size();
    if (steps == 0) {
        throw std::invalid_argument("distill: the song has no steps");
    }
    for (const auto& track : song.pitched) {
        if (track.size() != steps) {
            throw std::invalid_argument("distill: the tracks have different lengths");
        }
        for (const Step& step : track) {
            if (step.note >= kNoteCount || step.level >= kLevelCount) {
                throw std::invalid_argument("distill: a note or level is out of range");
            }
            if (step.level == 0 && step.note != 0) {
                throw std::invalid_argument("distill: a rest must have note 0");
            }
        }
    }
    for (const std::uint8_t level : song.noise) {
        if (level >= kLevelCount) {
            throw std::invalid_argument("distill: a note or level is out of range");
        }
    }
    if (static_cast<std::uint64_t>(steps) > kMaxTotalSamples / song.tick) {
        throw std::invalid_argument("distill: the song is too long (2^31 samples or more)");
    }
    return steps;
}

ReferenceSynth::ReferenceSynth(const Song& song) : song_(song) {
    const std::size_t steps = step_count(song);
    tuning_ = make_tuning(song.rate);
    wave_ = triangle_table();
    total_ = static_cast<std::uint64_t>(steps) * song.tick;
}

std::uint8_t ReferenceSynth::byte(std::uint64_t t, bool loop) const {
    if (!loop && t >= total_) {
        return 128;
    }
    const std::uint64_t tau = loop ? t % total_ : t;
    const std::size_t step = static_cast<std::size_t>(tau / song_.tick);
    const std::uint64_t reduced = t % (std::uint64_t{1} << tuning_.cycle_bits);

    int out = 128;
    for (int channel = 0; channel < kPitchedChannels; ++channel) {
        const Step& s = song_.pitched[static_cast<std::size_t>(channel)][step];
        const std::uint64_t phase = (reduced * tuning_.increments[static_cast<std::size_t>(s.note % 12)])
                                    << (s.note / 12);
        if (channel == 2) {
            const std::size_t index = static_cast<std::size_t>((phase >> (tuning_.cycle_bits - 6)) % kWaveSize);
            out += (static_cast<unsigned char>(wave_[index]) - kWaveBias) * s.level;
        } else {
            const int bit = static_cast<int>((phase >> (tuning_.cycle_bits - 1)) % 2);
            out += (bit * 2 - 1) * s.level * (channel == 0 ? kSquareGain0 : kSquareGain1);
        }
    }
    out += (noise_bit(t) * 2 - 1) * song_.noise[step] * kNoiseGain;
    return static_cast<std::uint8_t>(out);
}

std::uint8_t synth_byte(const Song& song, std::uint64_t t, bool loop) {
    return ReferenceSynth(song).byte(t, loop);
}

std::vector<float> synth_audio(const Song& song, bool loop, std::uint64_t count) {
    const ReferenceSynth synth(song);
    std::vector<float> audio(static_cast<std::size_t>(count));
    for (std::size_t t = 0; t < audio.size(); ++t) {
        audio[t] = (static_cast<float>(synth.byte(t, loop)) - 128.0f) / 128.0f;
    }
    return audio;
}

}  // namespace w2b::distill
