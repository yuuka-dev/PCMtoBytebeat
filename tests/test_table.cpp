// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "beat/emit.hpp"
#include "encode/table.hpp"
#include "fixtures.hpp"

using w2b::build_table_program;
using w2b::Dialect;
using w2b::emit;
using w2b::first_mismatch;
using w2b::pack6;
using w2b::pack8;
using w2b::ir::eval;
using w2b::ir::output_byte;

namespace {

std::vector<std::uint8_t> all_codes(int count) {
    std::vector<std::uint8_t> out;
    for (int i = 0; i < count; ++i) {
        out.push_back(static_cast<std::uint8_t>(i));
    }
    return out;
}

// 決まった並びの擬似乱数コード（mask は 63 か 255）．
std::vector<std::uint8_t> noise_codes(std::size_t n, std::uint32_t mask) {
    std::vector<std::uint8_t> out;
    std::uint32_t x = 12345;
    for (std::size_t i = 0; i < n; ++i) {
        x = x * 1664525U + 1013904223U;
        out.push_back(static_cast<std::uint8_t>((x >> 16) & mask));
    }
    return out;
}

bool all_in_alphabet(const std::string& s) {
    for (const char ch : s) {
        if (ch < 35 || ch > 98) {
            return false;
        }
    }
    return true;
}

// 8bit の復号式を整数演算で直接計算する（式テキストと同じ形）．
int decode8(const std::string& s, std::size_t t) {
    const std::size_t i = t + t / 3;
    const int v = s[i] * 64 + s[i + 1] - 2275;
    return (v >> (4 - static_cast<int>(t % 3) * 2)) & 255;
}

std::size_t count_occurrences(const std::string& text, const std::string& needle) {
    std::size_t count = 0;
    for (std::size_t pos = text.find(needle); pos != std::string::npos; pos = text.find(needle, pos + 1)) {
        ++count;
    }
    return count;
}

}  // namespace

TEST_CASE("T1: pack6 は全 64 値を '#'〜'b' の 1 文字にする") {
    const auto codes = all_codes(64);

    const std::string s = pack6(codes);

    REQUIRE(s.size() == 64);
    CHECK(s.front() == '#');
    CHECK(s[32] == 'C');
    CHECK(s.back() == 'b');
    for (std::size_t i = 0; i < s.size(); ++i) {
        CHECK(s[i] - 35 == codes[i]);
    }
    const std::vector<std::uint8_t> bad = {64};
    CHECK_THROWS_AS(pack6(bad), std::invalid_argument);
}

TEST_CASE("T2: pack8 は全 256 値を 4 文字 / 3 サンプルに詰め，復号式で戻る") {
    const auto codes = all_codes(256);

    const std::string s = pack8(codes);

    REQUIRE(s.size() == 344);  // 4 * ceil(256 / 3)
    CHECK(all_in_alphabet(s));
    for (std::size_t t = 0; t < codes.size(); ++t) {
        CAPTURE(t);
        CHECK(decode8(s, t) == codes[t]);
    }
    CHECK(pack8(std::vector<std::uint8_t>{0, 128, 255}) == "#+&b");
}

TEST_CASE("T3: 6bit・ループなし：全 t でビット一致し，末尾を超えたら 128") {
    auto codes = all_codes(64);
    const auto noise = noise_codes(1000, 63);
    codes.insert(codes.end(), noise.begin(), noise.end());
    const std::size_t n = codes.size();

    const auto program = build_table_program(codes, 6, false);

    std::size_t mismatches = 0;
    for (std::size_t t = 0; t < n; ++t) {
        mismatches += (output_byte(eval(program, static_cast<double>(t))) != (codes[t] << 2)) ? 1 : 0;
    }
    CHECK(mismatches == 0);
    CHECK(output_byte(eval(program, static_cast<double>(n))) == 128);
    CHECK(output_byte(eval(program, static_cast<double>(n + 1))) == 128);
    CHECK(output_byte(eval(program, static_cast<double>(10 * n))) == 128);
    CHECK_FALSE(first_mismatch(program, codes, 6, false).has_value());
}

TEST_CASE("T4: 6bit・ループあり：t % N で繰り返す") {
    const auto codes = noise_codes(257, 63);
    const std::size_t n = codes.size();

    const auto program = build_table_program(codes, 6, true);

    std::size_t mismatches = 0;
    for (std::size_t t = 0; t < 3 * n; ++t) {
        mismatches += (output_byte(eval(program, static_cast<double>(t))) != (codes[t % n] << 2)) ? 1 : 0;
    }
    CHECK(mismatches == 0);
    CHECK_FALSE(first_mismatch(program, codes, 6, true).has_value());
}

TEST_CASE("T5: 8bit・ループなし：端数のある長さでもビット一致し，末尾を超えたら 128") {
    for (const std::size_t n : {1, 2, 3, 4, 5, 256, 1000}) {
        CAPTURE(n);
        const auto codes = (n == 256) ? all_codes(256) : noise_codes(n, 255);

        const auto program = build_table_program(codes, 8, false);

        std::size_t mismatches = 0;
        for (std::size_t t = 0; t < n; ++t) {
            mismatches += (output_byte(eval(program, static_cast<double>(t))) != codes[t]) ? 1 : 0;
        }
        CHECK(mismatches == 0);
        CHECK(output_byte(eval(program, static_cast<double>(n))) == 128);
        CHECK(output_byte(eval(program, static_cast<double>(n + 7))) == 128);
        CHECK_FALSE(first_mismatch(program, codes, 8, false).has_value());
    }
}

TEST_CASE("T6: 8bit・ループあり：t % N で繰り返す") {
    for (const std::size_t n : {1, 2, 3, 4, 5, 256, 1000}) {
        CAPTURE(n);
        const auto codes = (n == 256) ? all_codes(256) : noise_codes(n, 255);

        const auto program = build_table_program(codes, 8, true);

        std::size_t mismatches = 0;
        for (std::size_t t = 0; t < 3 * n; ++t) {
            mismatches += (output_byte(eval(program, static_cast<double>(t))) != codes[t % n]) ? 1 : 0;
        }
        CHECK(mismatches == 0);
        CHECK_FALSE(first_mismatch(program, codes, 8, true).has_value());
    }
}

TEST_CASE("T7: emit した文字列リテラルから元のコード列に戻せる（全値）") {
    for (const Dialect dialect : {Dialect::Js, Dialect::C}) {
        CAPTURE(static_cast<int>(dialect));
        const auto unescape = (dialect == Dialect::Js) ? fx::unescape_js : fx::unescape_c;

        SUBCASE("6bit") {
            const auto codes = all_codes(64);
            const std::string expr = emit(build_table_program(codes, 6, false), dialect);

            const std::string raw = unescape(fx::first_literal(expr));

            REQUIRE(raw.size() == codes.size());
            for (std::size_t t = 0; t < codes.size(); ++t) {
                CHECK(((raw[t] - 35) << 2) == (codes[t] << 2));
            }
        }
        SUBCASE("8bit") {
            const auto codes = all_codes(256);
            const std::string expr = emit(build_table_program(codes, 8, false), dialect);

            const std::string literal = fx::first_literal(expr);
            const std::string raw = unescape(literal);

            REQUIRE(raw.size() == 344);
            for (std::size_t t = 0; t < codes.size(); ++t) {
                CHECK(decode8(raw, t) == codes[t]);
            }
            // js は文字列を 1 回だけ出して変数で使い回す．c は 2 回埋め込む．
            CHECK(count_occurrences(expr, "\"" + literal + "\"") == ((dialect == Dialect::Js) ? 1 : 2));
        }
    }
}

TEST_CASE("T8: 式テキストのゴールデン") {
    const std::vector<std::uint8_t> six = {0, 32, 63};
    const std::vector<std::uint8_t> eight = {0, 128, 255};

    SUBCASE("6bit") {
        CHECK(emit(build_table_program(six, 6, false), Dialect::Js) == "t<3?\"#Cb\".charCodeAt(t)-35<<2:128");
        CHECK(emit(build_table_program(six, 6, false), Dialect::C) == "t<3?\"#Cb\"[t]-35<<2:128");
        CHECK(emit(build_table_program(six, 6, true), Dialect::Js) == "\"#Cb\".charCodeAt(t%3)-35<<2");
        CHECK(emit(build_table_program(six, 6, true), Dialect::C) == "\"#Cb\"[t%3]-35<<2");
    }
    SUBCASE("8bit") {
        CHECK(emit(build_table_program(eight, 8, false), Dialect::Js) ==
              "s=\"#+&b\",t<3?s.charCodeAt(t+(t/3|0))*64+s.charCodeAt(t+(t/3|0)+1)-2275>>4-t%3*2:128");
        CHECK(emit(build_table_program(eight, 8, false), Dialect::C) ==
              "t<3?\"#+&b\"[t+(t/3|0)]*64+\"#+&b\"[t+(t/3|0)+1]-2275>>4-t%3*2:128");
        CHECK(emit(build_table_program(eight, 8, true), Dialect::Js) ==
              "s=\"#+&b\",s.charCodeAt(t%3+(t%3/3|0))*64+s.charCodeAt(t%3+(t%3/3|0)+1)-2275>>4-t%3%3*2");
    }
    SUBCASE("c 方言：データがトライグラフの並び（? ? =）になる場合") {
        // コード 28, 28, 26 は文字 '?', '?', '='
        // 期待値の js 側は，このソース自体がトライグラフを含まないよう \? で書く（\? は ? と同じ文字）．
        const std::vector<std::uint8_t> trigraph = {28, 28, 26};
        CHECK(emit(build_table_program(trigraph, 6, false), Dialect::C) == "t<3?\"?\\?=\"[t]-35<<2:128");
        CHECK(emit(build_table_program(trigraph, 6, false), Dialect::Js) == "t<3?\"?\?=\".charCodeAt(t)-35<<2:128");
    }
}

TEST_CASE("T9: first_mismatch は食い違った最初の t を返す") {
    const auto codes = noise_codes(100, 63);
    const auto program = build_table_program(codes, 6, false);

    SUBCASE("途中のサンプルが違う") {
        auto other = codes;
        other[5] = static_cast<std::uint8_t>(other[5] ^ 1);
        CHECK(first_mismatch(program, other, 6, false) == std::optional<std::uint64_t>(5));
    }
    SUBCASE("末尾の扱いが違う（ループなしの式をループありとして検証）") {
        auto shifted = codes;
        shifted[0] = 0;  // 先頭を 128 以外にしておく
        const auto p = build_table_program(shifted, 6, false);
        CHECK(first_mismatch(p, shifted, 6, true) == std::optional<std::uint64_t>(100));
    }
}

TEST_CASE("T10: 不正な入力は invalid_argument") {
    const std::vector<std::uint8_t> empty;
    const std::vector<std::uint8_t> one = {1};
    CHECK_THROWS_AS(build_table_program(empty, 6, false), std::invalid_argument);
    CHECK_THROWS_AS(build_table_program(one, 7, false), std::invalid_argument);
}
