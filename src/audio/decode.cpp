// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/decode.hpp"

#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>

#include "audio/dr_libs.hpp"

namespace w2b {

namespace {

// ファイル全体をメモリに読む．
// パスは std::filesystem::path のまま渡すので，Windows でも日本語パスが通る．
std::vector<unsigned char> read_all(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        throw std::runtime_error("cannot open input file: " + to_utf8(path));
    }
    const std::streamoff size = f.tellg();
    if (size < 0) {
        throw std::runtime_error("cannot read input file: " + to_utf8(path));
    }
    std::vector<unsigned char> data(static_cast<std::size_t>(size));
    f.seekg(0);
    if (!data.empty()) {
        f.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!f) {
            throw std::runtime_error("cannot read input file: " + to_utf8(path));
        }
    }
    return data;
}

bool has_magic(const std::vector<unsigned char>& data, const char* magic) {
    return data.size() >= 4 && std::memcmp(data.data(), magic, 4) == 0;
}

// インターリーブされた float を平均でモノラルにする．
DecodedAudio mixdown(const float* interleaved, std::uint64_t frames, std::uint32_t channels,
                     std::uint32_t sample_rate, SourceFormat format, const std::string& name) {
    if (interleaved == nullptr) {
        throw std::runtime_error(std::string("failed to decode ") + format_name(format) + " data: " + name);
    }
    if (frames == 0 || channels == 0 || sample_rate == 0) {
        throw std::runtime_error("input contains no audio: " + name);
    }
    DecodedAudio out;
    out.sample_rate = sample_rate;
    out.channels = channels;
    out.frames = frames;
    out.format = format;
    out.mono.resize(static_cast<std::size_t>(frames));
    const double scale = 1.0 / channels;
    for (std::size_t i = 0; i < out.mono.size(); ++i) {
        double acc = 0.0;
        for (std::uint32_t c = 0; c < channels; ++c) {
            acc += interleaved[i * channels + c];
        }
        out.mono[i] = static_cast<float>(acc * scale);
    }
    return out;
}

}  // namespace

const char* format_name(SourceFormat format) {
    switch (format) {
        case SourceFormat::Wav:
            return "wav";
        case SourceFormat::Flac:
            return "flac";
        case SourceFormat::Mp3:
            return "mp3";
    }
    return "unknown";
}

std::string to_utf8(const std::filesystem::path& path) {
    const std::u8string u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

DecodedAudio decode_file(const std::filesystem::path& path) {
    const std::vector<unsigned char> data = read_all(path);
    const std::string name = to_utf8(path);
    if (data.empty()) {
        throw std::runtime_error("input file is empty: " + name);
    }

    unsigned int channels = 0;
    unsigned int sample_rate = 0;

    if (has_magic(data, "RIFF") || has_magic(data, "RIFX") || has_magic(data, "RF64")) {
        drwav_uint64 frames = 0;
        const std::unique_ptr<float, void (*)(float*)> pcm(
            drwav_open_memory_and_read_pcm_frames_f32(data.data(), data.size(), &channels, &sample_rate, &frames,
                                                      nullptr),
            [](float* p) { drwav_free(p, nullptr); });
        return mixdown(pcm.get(), frames, channels, sample_rate, SourceFormat::Wav, name);
    }

    if (has_magic(data, "fLaC") || has_magic(data, "OggS")) {
        drflac_uint64 frames = 0;
        const std::unique_ptr<float, void (*)(float*)> pcm(
            drflac_open_memory_and_read_pcm_frames_f32(data.data(), data.size(), &channels, &sample_rate, &frames,
                                                       nullptr),
            [](float* p) { drflac_free(p, nullptr); });
        if (pcm == nullptr && has_magic(data, "OggS")) {
            // OggS は汎用コンテナの先頭．中身が FLAC でなければ（Vorbis / Opus など）読めない．
            throw std::runtime_error("unsupported Ogg stream (only Ogg FLAC is supported, not Vorbis or Opus): " +
                                     name);
        }
        return mixdown(pcm.get(), frames, channels, sample_rate, SourceFormat::Flac, name);
    }

    // 残りは MP3 として試す（MP3 には固定の先頭バイトが無い）．
    drmp3_config config{};
    drmp3_uint64 frames = 0;
    const std::unique_ptr<float, void (*)(float*)> pcm(
        drmp3_open_memory_and_read_pcm_frames_f32(data.data(), data.size(), &config, &frames, nullptr),
        [](float* p) { drmp3_free(p, nullptr); });
    if (pcm == nullptr) {
        throw std::runtime_error("unsupported or corrupt audio file (expected WAV, FLAC or MP3): " + name);
    }
    return mixdown(pcm.get(), frames, config.channels, config.sampleRate, SourceFormat::Mp3, name);
}

}  // namespace w2b
