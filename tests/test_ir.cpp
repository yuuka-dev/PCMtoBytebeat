// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

#include "beat/ir.hpp"

using namespace w2b::ir;

namespace {

// テーブルなしの式を t = 0 で評価する．
double ev(NodePtr root, double time = 0.0) {
    Program p;
    p.root = std::move(root);
    return eval(p, time);
}

NodePtr k(double v) {
    return constant(v);
}

NodePtr nan_node() {
    return mod(k(1), k(0));  // JS：1 % 0 は NaN
}

}  // namespace

TEST_CASE("I1: 四則と整数除算・剰余") {
    CHECK(ev(add(k(2), k(3))) == 5.0);
    CHECK(ev(sub(k(2), k(3))) == -1.0);
    CHECK(ev(mul(k(4), k(2.5))) == 10.0);
    CHECK(ev(t(), 7.0) == 7.0);

    CHECK(ev(idiv(k(7), k(2))) == 3.0);
    CHECK(ev(idiv(k(-7), k(2))) == -3.0);
    CHECK(ev(idiv(k(1), k(0))) == 0.0);

    CHECK(ev(mod(k(7), k(3))) == 1.0);
    CHECK(ev(mod(k(-7), k(3))) == -1.0);
    CHECK(std::isnan(ev(mod(k(1), k(0)))));
}

TEST_CASE("I2: シフトは ToInt32 してから行い，シフト量は & 31") {
    CHECK(ev(shl(k(1), k(31))) == -2147483648.0);
    CHECK(ev(shl(k(1), k(32))) == 1.0);
    CHECK(ev(shl(k(3), k(2))) == 12.0);
    CHECK(ev(shr(k(-8), k(1))) == -4.0);
    CHECK(ev(shr(k(4294967296.0 + 5.0), k(0))) == 5.0);
    CHECK(ev(shr(k(515), k(2))) == 128.0);

    CHECK(to_int32(2147483648.0) == std::numeric_limits<std::int32_t>::min());
    CHECK(to_int32(-1.5) == -1);
    CHECK(to_int32(std::numeric_limits<double>::quiet_NaN()) == 0);
    CHECK(to_int32(std::numeric_limits<double>::infinity()) == 0);
}

TEST_CASE("I3: 比較は 1 / 0 を返し，条件は 0 と NaN を偽とする") {
    CHECK(ev(lt(k(1), k(2))) == 1.0);
    CHECK(ev(lt(k(2), k(1))) == 0.0);
    CHECK(ev(lt(k(2), k(2))) == 0.0);
    CHECK(ev(lt(nan_node(), k(1))) == 0.0);

    CHECK(ev(cond(k(1), k(10), k(20))) == 10.0);
    CHECK(ev(cond(k(-1), k(10), k(20))) == 10.0);
    CHECK(ev(cond(k(0), k(10), k(20))) == 20.0);
    CHECK(ev(cond(nan_node(), k(10), k(20))) == 20.0);
}

TEST_CASE("I4: Index は文字コードを返し，範囲外は NaN") {
    Program p;
    p.tables = {"AB"};

    p.root = index(0, t());
    CHECK(eval(p, 0.0) == 65.0);
    CHECK(eval(p, 1.0) == 66.0);
    CHECK(eval(p, 0.9) == 65.0);  // 位置は 0 方向へ切り捨てる
    CHECK(std::isnan(eval(p, 2.0)));
    CHECK(std::isnan(eval(p, -1.0)));

    p.root = index(1, t());
    CHECK_THROWS_AS(eval(p, 0.0), std::invalid_argument);
}

TEST_CASE("I5: 出力バイトは ToInt32(v) & 255") {
    CHECK(output_byte(0.0) == 0);
    CHECK(output_byte(252.0) == 252);
    CHECK(output_byte(256.0) == 0);
    CHECK(output_byte(1023.0) == 255);
    CHECK(output_byte(-1.0) == 255);
    CHECK(output_byte(128.75) == 128);
    CHECK(output_byte(std::numeric_limits<double>::quiet_NaN()) == 0);
}

TEST_CASE("I6: 同じ部分木を 2 か所で共有しても評価できる") {
    const NodePtr x = add(t(), k(1));

    CHECK(ev(mul(x, x), 3.0) == 16.0);
}

TEST_CASE("I7: 壊れた IR は invalid_argument") {
    CHECK_THROWS_AS(add(nullptr, k(1)), std::invalid_argument);
    CHECK_THROWS_AS(cond(k(1), nullptr, k(1)), std::invalid_argument);
    CHECK_THROWS_AS(index(0, nullptr), std::invalid_argument);
    CHECK_THROWS_AS(eval(Program{}, 0.0), std::invalid_argument);
}
