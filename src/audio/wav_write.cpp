// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/wav_write.hpp"

#include <array>
#include <fstream>
#include <stdexcept>
#include <string>

#include "audio/decode.hpp"

namespace w2b {

namespace {

constexpr std::size_t kHeaderBytes = 44;

void put_tag(std::array<char, kHeaderBytes>& h, std::size_t at, const char* tag) {
    for (std::size_t i = 0; i < 4; ++i) {
        h[at + i] = tag[i];
    }
}

// リトルエンディアンで書く．
void put_u32(std::array<char, kHeaderBytes>& h, std::size_t at, std::uint32_t v) {
    for (std::size_t i = 0; i < 4; ++i) {
        h[at + i] = static_cast<char>((v >> (8 * i)) & 0xFFU);
    }
}

void put_u16(std::array<char, kHeaderBytes>& h, std::size_t at, std::uint16_t v) {
    h[at] = static_cast<char>(v & 0xFFU);
    h[at + 1] = static_cast<char>((v >> 8) & 0xFFU);
}

}  // namespace

void write_wav_u8(const std::filesystem::path& path, std::span<const std::uint8_t> samples,
                  std::uint32_t sample_rate) {
    // RIFF のサイズ欄は 32bit：36 + データ + パディングが収まること．
    constexpr std::uint64_t kMaxDataBytes = 0xFFFFFFFFULL - 36 - 1;
    if (samples.size() > kMaxDataBytes) {
        throw std::runtime_error("too many samples for a WAV file: " + to_utf8(path));
    }
    const std::uint32_t data_bytes = static_cast<std::uint32_t>(samples.size());
    const std::uint32_t pad = data_bytes % 2;  // チャンクは偶数バイトに揃える

    std::array<char, kHeaderBytes> h{};
    put_tag(h, 0, "RIFF");
    put_u32(h, 4, 36 + data_bytes + pad);
    put_tag(h, 8, "WAVE");
    put_tag(h, 12, "fmt ");
    put_u32(h, 16, 16);           // fmt チャンクの長さ
    put_u16(h, 20, 1);            // PCM
    put_u16(h, 22, 1);            // モノラル
    put_u32(h, 24, sample_rate);
    put_u32(h, 28, sample_rate);  // バイト/秒（1 サンプル = 1 バイト）
    put_u16(h, 32, 1);            // ブロックサイズ
    put_u16(h, 34, 8);            // ビット数
    put_tag(h, 36, "data");
    put_u32(h, 40, data_bytes);

    std::ofstream f(path, std::ios::binary);
    if (!f) {
        throw std::runtime_error("cannot open output file: " + to_utf8(path));
    }
    f.write(h.data(), static_cast<std::streamsize>(h.size()));
    f.write(reinterpret_cast<const char*>(samples.data()), static_cast<std::streamsize>(samples.size()));
    if (pad == 1) {
        f.put('\0');
    }
    f.flush();
    if (!f) {
        throw std::runtime_error("cannot write output file: " + to_utf8(path));
    }
}

}  // namespace w2b
