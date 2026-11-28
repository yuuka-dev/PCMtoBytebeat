// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "audio/decode.hpp"
#include "audio/quantize.hpp"
#include "audio/wav_write.hpp"
#include "beat/ir.hpp"
#include "beat/parse.hpp"
#include "encode/table.hpp"
#include "fixtures.hpp"
#include "render/render.hpp"

using w2b::guarded_length;
using w2b::render_bytes;
using w2b::write_wav_u8;
namespace ir = w2b::ir;

namespace {

std::vector<std::uint8_t> read_bytes(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    const std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return std::vector<std::uint8_t>(s.begin(), s.end());
}

std::uint32_t u32_at(const std::vector<std::uint8_t>& b, std::size_t i) {
    return static_cast<std::uint32_t>(b[i]) | (static_cast<std::uint32_t>(b[i + 1]) << 8) |
           (static_cast<std::uint32_t>(b[i + 2]) << 16) | (static_cast<std::uint32_t>(b[i + 3]) << 24);
}

std::uint32_t u16_at(const std::vector<std::uint8_t>& b, std::size_t i) {
    return static_cast<std::uint32_t>(b[i]) | (static_cast<std::uint32_t>(b[i + 1]) << 8);
}

std::string tag_at(const std::vector<std::uint8_t>& b, std::size_t i) {
    return std::string(b.begin() + static_cast<std::ptrdiff_t>(i), b.begin() + static_cast<std::ptrdiff_t>(i) + 4);
}

// 全域を使う適当なコード列．
std::vector<std::uint8_t> some_codes(std::size_t n, int bits) {
    std::vector<std::uint8_t> codes(n);
    const std::size_t levels = (bits == 6) ? 64 : 256;
    for (std::size_t i = 0; i < n; ++i) {
        codes[i] = static_cast<std::uint8_t>((i * 37 + 11) % levels);
    }
    return codes;
}

}  // namespace

TEST_CASE("W1: render_bytes は値を 0〜255 に折り返す") {
    ir::Program p;
    p.root = ir::t();

    const auto bytes = render_bytes(p, 400);

    REQUIRE(bytes.size() == 400);
    bool ok = true;
    for (std::size_t t = 0; t < bytes.size(); ++t) {
        ok = ok && (bytes[t] == (t & 255));
    }
    CHECK(ok);
    CHECK(render_bytes(p, 0).empty());
}

TEST_CASE("W2: table 式を書き戻すと量子化コードの出力バイトになる") {
    for (const int bits : {6, 8}) {
        CAPTURE(bits);
        const auto codes = some_codes(1000, bits);
        const ir::Program p = w2b::build_table_program(codes, bits, false);

        const auto bytes = render_bytes(p, codes.size() + 5);

        REQUIRE(bytes.size() == codes.size() + 5);
        bool ok = true;
        for (std::size_t t = 0; t < codes.size(); ++t) {
            ok = ok && (bytes[t] == w2b::output_byte_of(codes[t], bits));
        }
        CHECK(ok);
        for (std::size_t t = codes.size(); t < bytes.size(); ++t) {
            CHECK(bytes[t] == 128);
        }
    }
}

TEST_CASE("W3: guarded_length は根の t<N から長さを取る") {
    const auto codes = some_codes(100, 6);
    CHECK(guarded_length(w2b::build_table_program(codes, 6, false)) == std::optional<std::uint64_t>(100));
    CHECK(guarded_length(w2b::build_table_program(codes, 8, false)) == std::optional<std::uint64_t>(100));
    CHECK(guarded_length(w2b::parse_expression("t<8000?1:128")) == std::optional<std::uint64_t>(8000));

    CHECK_FALSE(guarded_length(w2b::build_table_program(codes, 6, true)).has_value());
    CHECK_FALSE(guarded_length(w2b::parse_expression("t")).has_value());
    CHECK_FALSE(guarded_length(w2b::parse_expression("1<t?1:128")).has_value());
    CHECK_FALSE(guarded_length(w2b::parse_expression("t<0?1:128")).has_value());
    CHECK_FALSE(guarded_length(w2b::parse_expression("t<(-5)?1:128")).has_value());
    CHECK_FALSE(guarded_length(w2b::parse_expression("t<t?1:128")).has_value());
    CHECK_FALSE(guarded_length(w2b::parse_expression("(t<8?1:2)+1")).has_value());

    SUBCASE("整数でない N と壊れた IR") {
        ir::Program p;
        p.root = ir::cond(ir::lt(ir::t(), ir::constant(2.5)), ir::constant(1), ir::constant(2));
        CHECK_FALSE(guarded_length(p).has_value());
        CHECK_FALSE(guarded_length(ir::Program{}).has_value());
    }
}

TEST_CASE("W4: write_wav_u8 は 8bit PCM モノラルのヘッダとデータを書く") {
    fx::TempDir dir;
    for (const std::size_t n : {std::size_t{0}, std::size_t{1}, std::size_t{1000}}) {
        CAPTURE(n);
        const auto samples = some_codes(n, 8);
        const auto path = dir.path() / ("out" + std::to_string(n) + ".wav");

        write_wav_u8(path, samples, 11025);

        const auto b = read_bytes(path);
        const std::size_t pad = n % 2;
        REQUIRE(b.size() == 44 + n + pad);
        CHECK(tag_at(b, 0) == "RIFF");
        CHECK(u32_at(b, 4) == b.size() - 8);
        CHECK(tag_at(b, 8) == "WAVE");
        CHECK(tag_at(b, 12) == "fmt ");
        CHECK(u32_at(b, 16) == 16);
        CHECK(u16_at(b, 20) == 1);      // PCM
        CHECK(u16_at(b, 22) == 1);      // モノラル
        CHECK(u32_at(b, 24) == 11025);  // サンプルレート
        CHECK(u32_at(b, 28) == 11025);  // バイト/秒
        CHECK(u16_at(b, 32) == 1);      // ブロックサイズ
        CHECK(u16_at(b, 34) == 8);      // ビット数
        CHECK(tag_at(b, 36) == "data");
        CHECK(u32_at(b, 40) == n);
        CHECK(std::vector<std::uint8_t>(b.begin() + 44, b.begin() + 44 + static_cast<std::ptrdiff_t>(n)) == samples);
        if (pad == 1) {
            CHECK(b.back() == 0);
        }
    }
}

TEST_CASE("W5: 書いた WAV を decode_file で読める") {
    fx::TempDir dir;
    const auto path = dir.path() / "out.wav";

    SUBCASE("レート・チャンネル数・長さ") {
        write_wav_u8(path, some_codes(1000, 8), 8000);
        const w2b::DecodedAudio audio = w2b::decode_file(path);
        CHECK(audio.format == w2b::SourceFormat::Wav);
        CHECK(audio.sample_rate == 8000);
        CHECK(audio.channels == 1);
        CHECK(audio.frames == 1000);
        CHECK(audio.mono.size() == 1000);
    }
    SUBCASE("128 が無音，0 と 255 が両端") {
        const std::vector<std::uint8_t> edge = {128, 0, 255};
        write_wav_u8(path, edge, 8000);
        const w2b::DecodedAudio audio = w2b::decode_file(path);
        REQUIRE(audio.mono.size() == 3);
        CHECK(std::abs(audio.mono[0]) < 0.01f);
        CHECK(std::abs(audio.mono[1] + 1.0f) < 0.01f);
        CHECK(std::abs(audio.mono[2] - 1.0f) < 0.01f);
    }
}

TEST_CASE("W6: 出力先に書けなければパスつきの例外") {
    fx::TempDir dir;
    const auto path = dir.path() / "no_such_dir" / "out.wav";
    const std::vector<std::uint8_t> samples = {128, 129};

    std::string message;
    try {
        write_wav_u8(path, samples, 8000);
    } catch (const std::runtime_error& e) {
        message = e.what();
    }
    CHECK(message.find("out.wav") != std::string::npos);
}
