// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "beat/emit.hpp"
#include "fixtures.hpp"

using namespace w2b::ir;
using w2b::Dialect;
using w2b::emit;

namespace {

NodePtr k(double v) {
    return constant(v);
}

std::string js(NodePtr root, std::vector<std::string> tables = {}) {
    return emit(Program{std::move(tables), std::move(root)}, Dialect::Js);
}

std::string c(NodePtr root, std::vector<std::string> tables = {}) {
    return emit(Program{std::move(tables), std::move(root)}, Dialect::C);
}

// テーブル 1 個を 1 回だけ引く式を出し，そのリテラル部分を取り出す．
std::string literal_of(const std::string& table, Dialect dialect) {
    return fx::first_literal(emit(Program{{table}, index(0, t())}, dialect));
}

std::string all_printable() {
    std::string s;
    for (int ch = 32; ch <= 126; ++ch) {
        s += static_cast<char>(ch);
    }
    return s;
}

}  // namespace

TEST_CASE("E1: 括弧は優先順位と結合性から最小限に付く") {
    CHECK(js(mul(add(t(), k(1)), k(2))) == "(t+1)*2");
    CHECK(js(sub(t(), sub(k(8), k(3)))) == "t-(8-3)");
    CHECK(js(sub(sub(t(), k(8)), k(3))) == "t-8-3");
    CHECK(js(mul(mod(mod(t(), k(8)), k(3)), k(2))) == "t%8%3*2");
    CHECK(js(mod(t(), mul(k(8), k(3)))) == "t%(8*3)");
    CHECK(js(shr(k(1), sub(k(4), mul(mod(t(), k(3)), k(2))))) == "1>>4-t%3*2");
    CHECK(js(add(t(), shl(t(), k(1)))) == "t+(t<<1)");
    CHECK(js(lt(add(t(), k(1)), shl(t(), k(2)))) == "t+1<t<<2");

    SUBCASE("整数除算は常に (a/b|0)") {
        CHECK(js(idiv(mod(t(), k(8)), k(3))) == "(t%8/3|0)");
        CHECK(js(idiv(t(), add(t(), k(1)))) == "(t/(t+1)|0)");
        CHECK(js(idiv(t(), mul(t(), k(2)))) == "(t/(t*2)|0)");
        CHECK(js(add(t(), idiv(t(), k(3)))) == "t+(t/3|0)");
    }
    SUBCASE("条件式") {
        CHECK(js(cond(lt(t(), k(8)), k(1), k(2))) == "t<8?1:2");
        CHECK(js(mul(k(2), cond(t(), k(1), k(0)))) == "2*(t?1:0)");
        CHECK(js(cond(cond(t(), k(1), k(0)), k(5), k(6))) == "(t?1:0)?5:6");
        CHECK(js(cond(t(), k(1), cond(t(), k(2), k(3)))) == "t?1:t?2:3");
    }
    SUBCASE("テーブル参照") {
        CHECK(js(shl(sub(index(0, t()), k(35)), k(2)), {"#Cb"}) == "\"#Cb\".charCodeAt(t)-35<<2");
        CHECK(c(shl(sub(index(0, t()), k(35)), k(2)), {"#Cb"}) == "\"#Cb\"[t]-35<<2");
        CHECK(c(index(0, mod(t(), k(3))), {"#Cb"}) == "\"#Cb\"[t%3]");
    }
    SUBCASE("テーブルを使わない式は両方言で同じ") {
        const NodePtr e = cond(lt(t(), k(8)), shr(mul(t(), k(3)), k(2)), idiv(t(), k(5)));
        CHECK(js(e) == "t<8?t*3>>2:(t/5|0)");
        CHECK(c(e) == js(e));
    }
}

TEST_CASE("E2: js は印字可能 95 文字すべてを往復でき，エスケープは \\ と \" だけ") {
    const std::string table = all_printable();

    const std::string literal = literal_of(table, Dialect::Js);

    CHECK(fx::unescape_js(literal) == table);
    CHECK(literal.size() == table.size() + 2);
}

TEST_CASE("E3: c は印字可能 95 文字すべてを往復できる") {
    const std::string table = all_printable();

    const std::string literal = literal_of(table, Dialect::C);

    CHECK(fx::unescape_c(literal) == table);
}

TEST_CASE("E4: c ではトライグラフになる並びを作らない") {
    // このテストのソース自体がトライグラフを含まないよう，連続する ? は \? で書く
    // （GCC / Clang は -Wtrigraphs で警告する．\? は ? と同じ文字）．
    const std::string qq = "?\?";
    std::vector<std::string> tables = {qq + "?", "a" + qq, qq + qq + "=", qq, "?a?"};
    for (const char ch : std::string("=(/)'<!>-")) {
        tables.push_back("a" + qq + ch + "b");
    }

    for (const std::string& table : tables) {
        CAPTURE(table);
        const std::string literal = literal_of(table, Dialect::C);
        CHECK(literal.find(qq) == std::string::npos);
        CHECK(fx::unescape_c(literal) == table);
    }

    SUBCASE("離れた ? はエスケープしない") {
        CHECK(literal_of("?a?", Dialect::C) == "?a?");
    }
    SUBCASE("js では ? をエスケープしない") {
        CHECK(literal_of("a" + qq + "=b", Dialect::Js) == "a" + qq + "=b");
    }
}

TEST_CASE("E5: 末尾の \\ と，\\ の直後の \" を正しくエスケープする") {
    SUBCASE("末尾が \\") {
        CHECK(js(index(0, t()), {"ab\\"}) == "\"ab\\\\\".charCodeAt(t)");
        CHECK(c(index(0, t()), {"ab\\"}) == "\"ab\\\\\"[t]");
    }
    SUBCASE("\\ の直後に \"") {
        const std::string table = "x\\\"y";
        CHECK(fx::unescape_js(literal_of(table, Dialect::Js)) == table);
        CHECK(fx::unescape_c(literal_of(table, Dialect::C)) == table);
    }
}

TEST_CASE("E6: js は 2 回以上引くテーブルだけ変数に入れ，c は毎回埋め込む") {
    SUBCASE("2 回参照") {
        const NodePtr e = add(index(0, t()), index(0, add(t(), k(1))));
        CHECK(js(e, {"AB"}) == "s=\"AB\",s.charCodeAt(t)+s.charCodeAt(t+1)");
        CHECK(c(e, {"AB"}) == "\"AB\"[t]+\"AB\"[t+1]");
    }
    SUBCASE("共有された部分木も参照回数に数える") {
        const NodePtr x = index(0, t());
        CHECK(js(add(x, x), {"AB"}) == "s=\"AB\",s.charCodeAt(t)+s.charCodeAt(t)");
    }
    SUBCASE("1 回だけのテーブルは直接埋め込む") {
        const NodePtr e = add(index(0, t()), add(index(1, t()), index(1, t())));
        CHECK(js(e, {"AB", "CD"}) == "s=\"CD\",\"AB\".charCodeAt(t)+(s.charCodeAt(t)+s.charCodeAt(t))");
    }
    SUBCASE("変数に入れるテーブルが複数あるときは s, s1, …") {
        const NodePtr e = add(add(index(0, t()), index(0, t())), add(index(1, t()), index(1, t())));
        CHECK(js(e, {"AB", "CD"}) ==
              "s=\"AB\",s1=\"CD\",s.charCodeAt(t)+s.charCodeAt(t)+(s1.charCodeAt(t)+s1.charCodeAt(t))");
    }
}

TEST_CASE("E7: 出せない IR は invalid_argument") {
    CHECK_THROWS_AS(js(index(0, t()), {"a\nb"}), std::invalid_argument);
    CHECK_THROWS_AS(js(index(0, t()), {std::string("a\x7f")}), std::invalid_argument);
    CHECK_THROWS_AS(c(index(0, t()), {std::string("a\x80")}), std::invalid_argument);
    CHECK_THROWS_AS(js(index(1, t()), {"AB"}), std::invalid_argument);
    CHECK_THROWS_AS(js(nullptr), std::invalid_argument);
    CHECK_THROWS_AS(js(k(0.5)), std::invalid_argument);
}

TEST_CASE("E8: 定数は整数で出し，負数は括弧で囲む") {
    CHECK(js(k(128)) == "128");
    CHECK(js(k(4294967296.0)) == "4294967296");
    CHECK(js(k(-5)) == "(-5)");
    CHECK(js(sub(t(), k(-1))) == "t-(-1)");
}

TEST_CASE("E9: 方言名") {
    CHECK(std::string(w2b::dialect_name(Dialect::Js)) == "js");
    CHECK(std::string(w2b::dialect_name(Dialect::C)) == "c");
}
