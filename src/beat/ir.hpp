// SPDX-License-Identifier: GPL-3.0-or-later
// Bytebeat 式の中間表現（AST）と評価器．
//
// 評価は JS 方言の意味論に合わせる：値は double，ビット演算は ToInt32，シフト量は & 31．
// JS と C で意味がずれる構文（素の `/` など）はノードとして持たない．
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace w2b::ir {

enum class Op {
    Const,  // 定数
    T,      // 変数 t
    Add,    // a + b
    Sub,    // a - b
    Mul,    // a * b
    IDiv,   // (a / b | 0)：0 方向へ切り捨てる整数除算．0 除算は 0
    Mod,    // a % b：符号は被除数に従う．0 での剰余は NaN
    Shl,    // a << b
    Shr,    // a >> b（算術シフト）
    Lt,     // a < b：1 または 0
    Cond,   // a ? b : c：a が 0 でも NaN でもなければ b
    Index,  // tables[table] の a 文字目の文字コード．範囲外は NaN
};

struct Node;
using NodePtr = std::shared_ptr<const Node>;

// ノードは不変．同じ部分木を複数の親から共有してよい．
struct Node {
    Op op = Op::Const;
    double value = 0.0;     // Const の値
    std::size_t table = 0;  // Index が引くテーブルの番号
    NodePtr a;
    NodePtr b;
    NodePtr c;
};

// 式ひとつ分．tables は Index が引く文字列（印字可能 ASCII のみを想定）．
struct Program {
    std::vector<std::string> tables;
    NodePtr root;
};

// ---- ノードを作る関数（子が null なら std::invalid_argument） ----
NodePtr constant(double value);
NodePtr t();
NodePtr add(NodePtr a, NodePtr b);
NodePtr sub(NodePtr a, NodePtr b);
NodePtr mul(NodePtr a, NodePtr b);
NodePtr idiv(NodePtr a, NodePtr b);
NodePtr mod(NodePtr a, NodePtr b);
NodePtr shl(NodePtr a, NodePtr b);
NodePtr shr(NodePtr a, NodePtr b);
NodePtr lt(NodePtr a, NodePtr b);
NodePtr cond(NodePtr condition, NodePtr if_true, NodePtr if_false);
NodePtr index(std::size_t table, NodePtr position);

// ---- 評価 ----
// 式を時刻 t で評価する．root が null，存在しないテーブルを引く，などの壊れた IR は std::invalid_argument．
double eval(const Program& program, double t);

// JS の ToInt32（NaN と ±inf は 0，それ以外は 2^32 で折り返す）．
std::int32_t to_int32(double value);

// プレイヤー（Bytebeat モード）が鳴らす値：ToInt32(value) & 255．
std::uint8_t output_byte(double value);

}  // namespace w2b::ir
