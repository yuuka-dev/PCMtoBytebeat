// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "beat/emit.hpp"
#include "beat/ir.hpp"
#include "beat/parse.hpp"
#include "encode/table.hpp"

using w2b::Dialect;
using w2b::emit;
using w2b::parse_expression;
using w2b::ParseError;
namespace ir = w2b::ir;

namespace {

// 式を時刻 t で評価した値．
double value(std::string_view text, double t = 0.0) {
    return ir::eval(parse_expression(text), t);
}

// t = 0..count-1 の出力バイト．
std::vector<int> bytes(std::string_view text, int count) {
    const ir::Program program = parse_expression(text);
    std::vector<int> out;
    for (int t = 0; t < count; ++t) {
        out.push_back(ir::output_byte(ir::eval(program, t)));
    }
    return out;
}

// ParseError のメッセージ．投げなければ空文字列．
std::string error_of(std::string_view text) {
    try {
        parse_expression(text);
    } catch (const ParseError& e) {
        return e.what();
    }
    return "";
}

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

// 印字可能な ASCII 95 文字（32〜126）すべて．
std::string printable_ascii() {
    std::string s;
    for (int c = 32; c <= 126; ++c) {
        s += static_cast<char>(c);
    }
    return s;
}

// 全ノード種別を含む式．テーブルは "HELLO"．
ir::Program all_ops_program() {
    using namespace w2b::ir;
    Program p;
    p.tables = {"HELLO"};
    const auto looked_up = index(0, mod(t(), constant(5)));
    const auto if_true = add(mul(looked_up, constant(2)), idiv(shl(t(), constant(2)), constant(3)));
    const auto if_false = sub(shr(t(), constant(1)), constant(-4));
    p.root = cond(lt(mod(t(), constant(7)), constant(3)), if_true, if_false);
    return p;
}

// 同じテーブルを 2 回引く式（js では先頭に代入が出る）．
ir::Program twice_program() {
    using namespace w2b::ir;
    Program p;
    p.tables = {"HELLO"};
    p.root = add(index(0, mod(t(), constant(5))), index(0, mod(add(t(), constant(1)), constant(5))));
    return p;
}

}  // namespace

TEST_CASE("P1: Phase 1 のゴールデン式を読んで評価できる") {
    CHECK(bytes(R"x(t<3?"#Cb".charCodeAt(t)-35<<2:128)x", 4) == std::vector<int>{0, 128, 252, 128});
    CHECK(bytes(R"x(t<3?"#Cb"[t]-35<<2:128)x", 4) == std::vector<int>{0, 128, 252, 128});
    CHECK(bytes(R"x("#Cb".charCodeAt(t%3)-35<<2)x", 6) == std::vector<int>{0, 128, 252, 0, 128, 252});
    CHECK(bytes(R"x(s="#+&b",t<3?s.charCodeAt(t+(t/3|0))*64+s.charCodeAt(t+(t/3|0)+1)-2275>>4-t%3*2:128)x", 4) ==
          std::vector<int>{0, 128, 255, 128});
}

TEST_CASE("P2: 優先順位と結合") {
    CHECK(value("1+2*3") == 7);
    CHECK(value("(1+2)*3") == 9);
    CHECK(value("8-3-2") == 3);
    CHECK(value("8-(3-2)") == 7);
    CHECK(value("2*3%4") == 2);
    CHECK(value("7%4*2") == 6);
    CHECK(value("1<<2+1") == 8);
    CHECK(value("64>>1>>2") == 8);
    CHECK(value("1+2<4") == 1);
    CHECK(value("3<2<1") == 1);  // (3<2)<1
    CHECK(value("1<2?3:4") == 3);
    CHECK(value("2<1?3:4") == 4);
    CHECK(value("0?1:0?2:3") == 3);
    CHECK(value("1?0?5:6:7") == 6);
    CHECK(value("(7/2|0)") == 3);
    CHECK(value("((9/2|0)/2|0)") == 2);
    CHECK(value("(t%8/3|0)", 7) == 2);
    CHECK(value("5-(-1)") == 6);
    CHECK(value("(-3)*2") == -6);
    CHECK(value("t", 42) == 42);
    CHECK(value("t<8?1:2", 7) == 1);
    CHECK(value("t<8?1:2", 8) == 2);
}

TEST_CASE("P3: 全ノード種別を含む式が emit → parse で往復する") {
    for (const ir::Program& original : {all_ops_program(), twice_program()}) {
        for (const Dialect dialect : {Dialect::Js, Dialect::C}) {
            const std::string text = emit(original, dialect);
            CAPTURE(text);
            const ir::Program parsed = parse_expression(text);
            CHECK(emit(parsed, dialect) == text);
            bool same = true;
            for (int t = 0; t < 300; ++t) {
                same = same && (ir::eval(parsed, t) == ir::eval(original, t));
            }
            CHECK(same);
        }
    }
}

TEST_CASE("P4: table 方式の式が emit → parse で往復する") {
    for (const int bits : {6, 8}) {
        // 全値 + 3 の倍数にならない端数．
        std::vector<std::uint8_t> codes;
        const int levels = (bits == 6) ? 64 : 256;
        for (int v = 0; v < levels; ++v) {
            codes.push_back(static_cast<std::uint8_t>(v));
        }
        codes.push_back(static_cast<std::uint8_t>(levels / 2));
        REQUIRE(codes.size() % 3 != 0);

        for (const bool loop : {false, true}) {
            for (const Dialect dialect : {Dialect::Js, Dialect::C}) {
                CAPTURE(bits);
                CAPTURE(loop);
                CAPTURE(w2b::dialect_name(dialect));
                const std::string text = emit(w2b::build_table_program(codes, bits, loop), dialect);
                const ir::Program parsed = parse_expression(text);
                CHECK_FALSE(w2b::first_mismatch(parsed, codes, bits, loop).has_value());
            }
        }
    }
}

TEST_CASE("P5: 文字列リテラルのエスケープを解く") {
    SUBCASE("印字可能な 95 文字すべて（emit がエスケープしたもの）") {
        ir::Program p;
        p.tables = {printable_ascii()};
        p.root = ir::index(0, ir::t());
        for (const Dialect dialect : {Dialect::Js, Dialect::C}) {
            const ir::Program parsed = parse_expression(emit(p, dialect));
            REQUIRE(parsed.tables.size() == 1);
            CHECK(parsed.tables[0] == printable_ascii());
        }
    }
    SUBCASE("手書きのリテラル") {
        const ir::Program parsed = parse_expression(R"x("a\\b\"c\?d"[t])x");
        REQUIRE(parsed.tables.size() == 1);
        CHECK(parsed.tables[0] == std::string("a\\b\"c?d"));
    }
    SUBCASE("c 方言で ? が続くテーブル") {
        ir::Program p;
        p.tables = {std::string(5, '?') + "=" + std::string(2, '?')};
        p.root = ir::index(0, ir::t());
        const ir::Program parsed = parse_expression(emit(p, Dialect::C));
        CHECK(parsed.tables[0] == p.tables[0]);
    }
}

TEST_CASE("P6: 文字列リテラルの誤り") {
    CHECK(contains(error_of(R"x("a\nb"[t])x"), "escape"));
    CHECK(contains(error_of(R"x("abc)x"), "unterminated"));
    CHECK(contains(error_of(R"x("abc\)x"), "unterminated"));
    CHECK_FALSE(error_of(std::string("\"a\tb\"[t]")).empty());
    CHECK_FALSE(error_of(std::string("\"a\nb\"[t]")).empty());
    CHECK_FALSE(error_of(std::string("\"a\x7f") + "b\"[t]").empty());
    CHECK_FALSE(error_of(std::string("\"\xe3\x81\x82\"[t]")).empty());
}

TEST_CASE("P7: 先頭の代入で名前を付けたテーブルを引ける") {
    CHECK(value(R"x(s="AB",s.charCodeAt(t)+s.charCodeAt(t+1))x") == 65 + 66);
    CHECK(value(R"x(s="AB",s1="CD",s.charCodeAt(0)+s1.charCodeAt(1))x") == 65 + 68);
    CHECK(value(R"x(s="AB",s[t+1])x") == 66);
    CHECK(value(R"x(tbl_2="AB",tbl_2[t])x") == 65);

    CHECK(contains(error_of(R"x(x.charCodeAt(t))x"), "unknown name 'x'"));
    CHECK(contains(error_of(R"x(s="A",s="B",s[0])x"), "twice"));
    CHECK_FALSE(error_of(R"x(t="A",t)x").empty());
    CHECK_FALSE(error_of(R"x(s="A",s)x").empty());
    CHECK_FALSE(error_of(R"x(s="A")x").empty());
    CHECK_FALSE(error_of(R"x(s=1,s[0])x").empty());
}

TEST_CASE("P8: 同じ中身のリテラルは 1 つのテーブルにまとめる") {
    CHECK(parse_expression(R"x("AB"[t]+"AB"[t+1])x").tables.size() == 1);
    CHECK(parse_expression(R"x("AB"[t]+"AC"[t+1])x").tables.size() == 2);
    CHECK(parse_expression(R"x(s="AB",s[t]+"AB"[t+1])x").tables.size() == 1);
    CHECK(value(R"x("AB"[t]+"AC"[t+1])x") == 65 + 67);
}

TEST_CASE("P9: 空白・改行・BOM を読み飛ばす") {
    const std::string canonical = R"x(t<3?"#Cb".charCodeAt(t)-35<<2:128)x";
    const std::vector<std::string> variants = {
        canonical + "\n",
        canonical + "\r\n",
        "  " + canonical + " \t ",
        "\xEF\xBB\xBF" + canonical,
        "t < 3 ?\r\n\t\"#Cb\" . charCodeAt ( t ) - 35 << 2\n: 128",
    };
    for (const std::string& text : variants) {
        CAPTURE(text);
        CHECK(emit(parse_expression(text), Dialect::Js) == canonical);
    }
    SUBCASE("文字列の中の空白は残す") {
        CHECK(parse_expression("\" a b \"[t]").tables[0] == " a b ");
    }
    SUBCASE("c 方言の空白入り") {
        CHECK(emit(parse_expression("s = \"AB\" , s [ t ] + ( 7 / 2 | 0 ) + ( - 1 )"), Dialect::C) ==
              "\"AB\"[t]+(7/2|0)+(-1)");
    }
}

TEST_CASE("P10: 文法エラーは位置つきの 1 行で伝える") {
    const std::vector<std::string> cases = {
        "",
        "   \n",
        "t+",
        "(t",
        "t t",
        "t)",
        "()",
        "t/2",
        "(t/2)",
        "(1+t/2|0)",
        "(t/2|1)",
        "(t/2|0",
        "(t/2/2|0)",
        "(t/2*2|0)",
        "t|1",
        "(t|0)",
        "x",
        "Math.sin(t)",
        "99999999999999999999",
        "1.5",
        "0x10",
        "1e3",
        "t&1",
        "t>1",
        "t>>>1",
        "t<=1",
        "-t",
        "-1",
        "(-t)",
        "t<",
        "t?1",
        "t?1:",
        R"x("abc")x",
        R"x("abc".foo(t))x",
        "\"abc\".charCodeAt(t",
        "\"abc\".charCodeAt(t)x",
        R"x("abc".charCodeAt t)x",
        "t%010",  // 非 strict の JS では 8 進（= 8）．10 として読むと値がずれる
        "t%08",
        "00",
        R"x("abc"[t)x",
        "t,t",
        "\xe3\x81\x82",
    };
    for (const std::string& text : cases) {
        CAPTURE(text);
        const std::string message = error_of(text);
        CHECK(message.rfind("parse error at offset ", 0) == 0);
        CHECK(std::count(message.begin(), message.end(), '\n') == 0);
    }

    SUBCASE("位置は先頭からのバイト数") {
        CHECK(contains(error_of("t+"), "offset 2:"));
        CHECK(contains(error_of("t t"), "offset 2:"));
        CHECK(contains(error_of("t/2"), "offset 1:"));
        CHECK(contains(error_of("1+x"), "offset 2:"));
    }
    SUBCASE("素の / と | は理由を伝える") {
        CHECK(contains(error_of("t/2"), "(a/b|0)"));
        CHECK(contains(error_of("t|1"), "(a/b|0)"));
        CHECK(contains(error_of("(t/2|1)"), "(a/b|0)"));
    }
}

TEST_CASE("P11: 深すぎる式はエラーにする（スタックを使い切らない）") {
    SUBCASE("括弧 1 万重") {
        const std::string text = std::string(10000, '(') + "t" + std::string(10000, ')');
        CHECK(contains(error_of(text), "nested too deeply"));
    }
    SUBCASE("10 万項の和") {
        std::string text = "t";
        for (int i = 0; i < 100000; ++i) {
            text += "+t";
        }
        CHECK(contains(error_of(text), "nested too deeply"));
    }
    SUBCASE("?: を 5000 段") {
        std::string text;
        for (int i = 0; i < 5000; ++i) {
            text += "t<1?1:";
        }
        text += "0";
        CHECK(contains(error_of(text), "nested too deeply"));
    }
    SUBCASE("添字を 5000 段") {
        std::string text;
        for (int i = 0; i < 5000; ++i) {
            text += "\"A\"[";
        }
        text += "0" + std::string(5000, ']');
        CHECK(contains(error_of(text), "nested too deeply"));
    }
    SUBCASE("上限の内側は読める") {
        const std::string parens = std::string(50, '(') + "t" + std::string(50, ')');
        CHECK(value(parens, 9) == 9);
        std::string sum = "t";
        for (int i = 0; i < 500; ++i) {
            sum += "+t";
        }
        CHECK(value(sum, 2) == 1002);
    }
}

TEST_CASE("P12: 100 万文字のテーブルを含む式を読める") {
    std::vector<std::uint8_t> codes(1000000);
    for (std::size_t i = 0; i < codes.size(); ++i) {
        codes[i] = static_cast<std::uint8_t>((i * 7 + 3) % 64);
    }
    const std::string text = emit(w2b::build_table_program(codes, 6, false), Dialect::Js);

    const ir::Program parsed = parse_expression(text);

    REQUIRE(parsed.tables.size() == 1);
    CHECK(parsed.tables[0].size() == codes.size());
    CHECK(ir::output_byte(ir::eval(parsed, 0)) == codes.front() << 2);
    CHECK(ir::output_byte(ir::eval(parsed, 999999)) == codes.back() << 2);
    CHECK(ir::output_byte(ir::eval(parsed, 1000000)) == 128);
}
