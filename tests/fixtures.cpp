// SPDX-License-Identifier: GPL-3.0-or-later
#include "fixtures.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <random>
#include <stdexcept>

namespace fx {

namespace {

void put_le16(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFF));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
}

void put_le32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    put_le16(out, v & 0xFFFF);
    put_le16(out, (v >> 16) & 0xFFFF);
}

void put_be16(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>(v & 0xFF));
}

void put_tag(std::vector<std::uint8_t>& out, const char* tag) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(tag[i]));
    }
}

// WAV ヘッダ（44 バイト）．format は 1 = PCM，3 = IEEE float．
std::vector<std::uint8_t> wav_header(std::uint16_t format, std::uint16_t channels, std::uint32_t rate,
                                     std::uint16_t bits, std::uint32_t data_bytes) {
    std::vector<std::uint8_t> out;
    const std::uint32_t block_align = static_cast<std::uint32_t>(channels) * bits / 8;
    put_tag(out, "RIFF");
    put_le32(out, 36 + data_bytes);
    put_tag(out, "WAVE");
    put_tag(out, "fmt ");
    put_le32(out, 16);
    put_le16(out, format);
    put_le16(out, channels);
    put_le32(out, rate);
    put_le32(out, rate * block_align);
    put_le16(out, block_align);
    put_le16(out, bits);
    put_tag(out, "data");
    put_le32(out, data_bytes);
    return out;
}

// FLAC のフレームヘッダ用 CRC-8（多項式 0x07，初期値 0）．
std::uint8_t crc8(const std::vector<std::uint8_t>& d, std::size_t begin, std::size_t end) {
    std::uint32_t crc = 0;
    for (std::size_t i = begin; i < end; ++i) {
        crc ^= d[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x80) ? ((crc << 1) ^ 0x07) : (crc << 1);
            crc &= 0xFF;
        }
    }
    return static_cast<std::uint8_t>(crc);
}

// FLAC のフレーム用 CRC-16（多項式 0x8005，初期値 0）．
std::uint16_t crc16(const std::vector<std::uint8_t>& d, std::size_t begin, std::size_t end) {
    std::uint32_t crc = 0;
    for (std::size_t i = begin; i < end; ++i) {
        crc ^= static_cast<std::uint32_t>(d[i]) << 8;
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x8000) ? ((crc << 1) ^ 0x8005) : (crc << 1);
            crc &= 0xFFFF;
        }
    }
    return static_cast<std::uint16_t>(crc);
}

}  // namespace

std::vector<float> sine(double freq, double amp, std::uint32_t rate, std::size_t n, double phase) {
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / rate;
        out[i] = static_cast<float>(amp * std::sin(2.0 * kPi * freq * t + phase));
    }
    return out;
}

std::vector<float> constant(float value, std::size_t n) {
    return std::vector<float>(n, value);
}

std::vector<float> square(double freq, double amp, std::uint32_t rate, std::size_t n) {
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double cycles = freq * static_cast<double>(i) / rate;
        const double frac = cycles - std::floor(cycles);
        out[i] = static_cast<float>(frac < 0.5 ? amp : -amp);
    }
    return out;
}

double amplitude_at(std::span<const float> x, double freq, std::uint32_t rate) {
    if (x.empty()) {
        return 0.0;
    }
    double s = 0.0;
    double c = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double w = 2.0 * kPi * freq * static_cast<double>(i) / rate;
        s += x[i] * std::sin(w);
        c += x[i] * std::cos(w);
    }
    const double scale = 2.0 / static_cast<double>(x.size());
    return std::hypot(s * scale, c * scale);
}

double rms(std::span<const float> x) {
    if (x.empty()) {
        return 0.0;
    }
    double acc = 0.0;
    for (const float v : x) {
        acc += static_cast<double>(v) * v;
    }
    return std::sqrt(acc / static_cast<double>(x.size()));
}

std::size_t rising_zero_crossings(std::span<const float> x) {
    std::size_t count = 0;
    for (std::size_t i = 1; i < x.size(); ++i) {
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
            ++count;
        }
    }
    return count;
}

std::span<const float> middle(std::span<const float> x) {
    const std::size_t skip = x.size() / 10;
    return x.subspan(skip, x.size() - 2 * skip);
}

TempDir::TempDir() {
    static std::atomic<unsigned> counter{0};
    std::random_device rd;
    const auto name = "wav2beat_test_" + std::to_string(rd()) + "_" + std::to_string(counter++);
    path_ = std::filesystem::temp_directory_path() / name;
    std::filesystem::create_directories(path_);
}

TempDir::~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
}

std::vector<std::int16_t> to_pcm16(std::span<const float> x) {
    std::vector<std::int16_t> out(x.size());
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double v = std::clamp(static_cast<double>(x[i]), -1.0, 1.0);
        out[i] = static_cast<std::int16_t>(std::lround(v * 32767.0));
    }
    return out;
}

void write_bytes(const std::filesystem::path& path, std::span<const std::uint8_t> bytes) {
    std::ofstream f(path, std::ios::binary);
    if (!f) {
        throw std::runtime_error("fixture: cannot create file");
    }
    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

void write_wav_pcm16(const std::filesystem::path& path, std::span<const std::int16_t> interleaved,
                     std::uint32_t rate, std::uint16_t channels) {
    auto out = wav_header(1, channels, rate, 16, static_cast<std::uint32_t>(interleaved.size() * 2));
    for (const std::int16_t s : interleaved) {
        put_le16(out, static_cast<std::uint16_t>(s));
    }
    write_bytes(path, out);
}

void write_wav_f32(const std::filesystem::path& path, std::span<const float> interleaved,
                   std::uint32_t rate, std::uint16_t channels) {
    auto out = wav_header(3, channels, rate, 32, static_cast<std::uint32_t>(interleaved.size() * 4));
    for (const float s : interleaved) {
        std::uint32_t bits = 0;
        static_assert(sizeof(bits) == sizeof(s));
        std::copy_n(reinterpret_cast<const std::uint8_t*>(&s), 4, reinterpret_cast<std::uint8_t*>(&bits));
        put_le32(out, bits);  // テストを動かす環境はリトルエンディアン前提
    }
    write_bytes(path, out);
}

void write_flac16(const std::filesystem::path& path, std::span<const std::int16_t> mono, std::uint32_t rate) {
    const std::size_t block = 4096;
    std::vector<std::uint8_t> out;
    put_tag(out, "fLaC");
    // メタデータブロックヘッダ：最終ブロック，種別 0（STREAMINFO），長さ 34
    out.insert(out.end(), {0x80, 0x00, 0x00, 0x22});
    put_be16(out, static_cast<std::uint32_t>(block));  // 最小ブロックサイズ
    put_be16(out, static_cast<std::uint32_t>(block));  // 最大ブロックサイズ
    out.insert(out.end(), 6, 0x00);                    // 最小・最大フレームサイズ（不明）
    // サンプルレート 20bit ／ チャンネル数-1 3bit ／ ビット深度-1 5bit ／ 総サンプル数 36bit
    const std::uint64_t packed = (static_cast<std::uint64_t>(rate) << 44) | (static_cast<std::uint64_t>(15) << 36) |
                                 static_cast<std::uint64_t>(mono.size());
    for (int shift = 56; shift >= 0; shift -= 8) {
        out.push_back(static_cast<std::uint8_t>((packed >> shift) & 0xFF));
    }
    out.insert(out.end(), 16, 0x00);  // MD5（未計算）

    std::size_t frame_no = 0;
    for (std::size_t pos = 0; pos < mono.size(); pos += block, ++frame_no) {
        if (frame_no >= 128) {
            throw std::logic_error("fixture: write_flac16 supports up to 128 frames");
        }
        const std::size_t n = std::min(block, mono.size() - pos);
        const std::size_t start = out.size();
        out.push_back(0xFF);
        out.push_back(0xF8);  // 同期コード，固定ブロックサイズ
        out.push_back(0x70);  // ブロックサイズはヘッダ末尾の 16bit ／ サンプルレートは STREAMINFO
        out.push_back(0x00);  // モノラル ／ ビット深度は STREAMINFO
        out.push_back(static_cast<std::uint8_t>(frame_no));  // フレーム番号（128 未満なので 1 バイト）
        put_be16(out, static_cast<std::uint32_t>(n - 1));
        out.push_back(crc8(out, start, out.size()));
        out.push_back(0x02);  // verbatim サブフレーム
        for (std::size_t i = 0; i < n; ++i) {
            put_be16(out, static_cast<std::uint16_t>(mono[pos + i]));
        }
        put_be16(out, crc16(out, start, out.size()));
    }
    write_bytes(path, out);
}

void write_silent_mp3(const std::filesystem::path& path, int frames) {
    // MPEG-1 Layer III，CRC なし，128 kbps，44100 Hz，パディングなし，モノラル
    // フレーム長 = 144 * 128000 / 44100 = 417 バイト．サイド情報と本体をすべて 0 にすると無音になる．
    const std::size_t frame_bytes = 417;
    std::vector<std::uint8_t> out;
    for (int i = 0; i < frames; ++i) {
        const std::size_t start = out.size();
        out.insert(out.end(), {0xFF, 0xFB, 0x90, 0xC0});
        out.resize(start + frame_bytes, 0x00);
    }
    write_bytes(path, out);
}

std::string first_literal(const std::string& expr) {
    const std::size_t open = expr.find('"');
    if (open == std::string::npos) {
        throw std::runtime_error("fixture: no string literal in expression");
    }
    std::string out;
    for (std::size_t i = open + 1; i < expr.size(); ++i) {
        if (expr[i] == '\\' && i + 1 < expr.size()) {
            out += expr[i];
            out += expr[++i];
        } else if (expr[i] == '"') {
            return out;
        } else {
            out += expr[i];
        }
    }
    throw std::runtime_error("fixture: unterminated string literal");
}

std::string unescape_js(const std::string& literal) {
    std::string out;
    for (std::size_t i = 0; i < literal.size(); ++i) {
        if (literal[i] == '\\' && i + 1 < literal.size()) {
            ++i;
        }
        out += literal[i];
    }
    return out;
}

std::string unescape_c(const std::string& literal) {
    // トライグラフ：??= ??( ??/ ??) ??' ??< ??! ??> ??-  →  # [ \ ] ^ { | } ~
    const std::string from = "=(/)'<!>-";
    const std::string to = "#[\\]^{|}~";
    std::string replaced;
    for (std::size_t i = 0; i < literal.size(); ++i) {
        if (i + 2 < literal.size() && literal[i] == '?' && literal[i + 1] == '?') {
            const std::size_t k = from.find(literal[i + 2]);
            if (k != std::string::npos) {
                replaced += to[k];
                i += 2;
                continue;
            }
        }
        replaced += literal[i];
    }
    return unescape_js(replaced);  // 使うエスケープ（\\ \" \?）は「バックスラッシュを外す」だけで解ける
}

}  // namespace fx
