// SPDX-License-Identifier: GPL-3.0-or-later
#include "beat/emit.hpp"

#include <cmath>
#include <stdexcept>
#include <vector>

namespace w2b {

namespace {

// 演算子の優先順位（大きいほど強く結合する）．
// ここで使う範囲（* / %  >  + -  >  << >>  >  <  >  ?:）は JS と C で順位が同じ．
constexpr int kPrecCond = 1;
constexpr int kPrecLt = 4;
constexpr int kPrecShift = 5;
constexpr int kPrecAdd = 6;
constexpr int kPrecMul = 7;
constexpr int kPrecPrimary = 9;

struct Text {
    std::string text;
    int prec;
};

// 文字列リテラルの中身をエスケープする．
std::string escape(const std::string& table, Dialect dialect) {
    std::string out;
    out.reserve(table.size() + table.size() / 32 + 2);
    char prev = '\0';
    for (const char ch : table) {
        const unsigned char u = static_cast<unsigned char>(ch);
        if (u < 32 || u > 126) {
            throw std::invalid_argument("emit: table contains a non-printable character");
        }
        if (ch == '\\' || ch == '"') {
            out += '\\';
            out += ch;
        } else if (ch == '?' && prev == '?' && dialect == Dialect::C) {
            // `??` の並びを作らなければトライグラフ（??= など）にならない．
            out += "\\?";
        } else {
            out += ch;
        }
        prev = ch;
    }
    return out;
}

// テーブルごとの参照回数を数える（共有された部分木は出力される回数だけ数える）．
void count_references(const ir::Program& program, const ir::Node* node, std::vector<std::size_t>& counts) {
    if (node == nullptr) {
        throw std::invalid_argument("emit: node is null");
    }
    if (node->op == ir::Op::Index) {
        if (node->table >= program.tables.size()) {
            throw std::invalid_argument("emit: table index is out of range");
        }
        ++counts[node->table];
    }
    for (const ir::NodePtr* child : {&node->a, &node->b, &node->c}) {
        if (*child) {
            count_references(program, child->get(), counts);
        }
    }
}

std::string constant_text(double value) {
    constexpr double kMaxExactInteger = 9007199254740992.0;  // 2^53
    if (!std::isfinite(value) || value != std::trunc(value) || std::abs(value) > kMaxExactInteger) {
        throw std::invalid_argument("emit: only integer constants are supported");
    }
    const long long v = static_cast<long long>(value);
    // 負数は括弧で囲む（`a- -1` や `a--1` のような並びを作らない）．
    return (v < 0) ? "(" + std::to_string(v) + ")" : std::to_string(v);
}

class Emitter {
public:
    Emitter(Dialect dialect, std::vector<std::string> table_refs)
        : dialect_(dialect), table_refs_(std::move(table_refs)) {}

    Text node(const ir::Node* n) const {
        if (n == nullptr) {
            throw std::invalid_argument("emit: node is null");
        }
        switch (n->op) {
            case ir::Op::Const:
                return {constant_text(n->value), kPrecPrimary};
            case ir::Op::T:
                return {"t", kPrecPrimary};
            case ir::Op::Add:
                return binary(n, "+", kPrecAdd);
            case ir::Op::Sub:
                return binary(n, "-", kPrecAdd);
            case ir::Op::Mul:
                return binary(n, "*", kPrecMul);
            case ir::Op::Mod:
                return binary(n, "%", kPrecMul);
            case ir::Op::Shl:
                return binary(n, "<<", kPrecShift);
            case ir::Op::Shr:
                return binary(n, ">>", kPrecShift);
            case ir::Op::Lt:
                return binary(n, "<", kPrecLt);
            case ir::Op::IDiv:
                // JS の `/` は浮動小数，C は整数．`|0` を付けた形はどちらでも 0 方向への切り捨てになる．
                return {"(" + binary(n, "/", kPrecMul).text + "|0)", kPrecPrimary};
            case ir::Op::Cond:
                return {wrap(n->a.get(), kPrecCond + 1) + "?" + wrap(n->b.get(), kPrecCond) + ":" +
                            wrap(n->c.get(), kPrecCond),
                        kPrecCond};
            case ir::Op::Index: {
                const std::string& ref = table_refs_.at(n->table);
                const std::string pos = node(n->a.get()).text;
                if (dialect_ == Dialect::Js) {
                    return {ref + ".charCodeAt(" + pos + ")", kPrecPrimary};
                }
                return {ref + "[" + pos + "]", kPrecPrimary};
            }
        }
        throw std::invalid_argument("emit: unknown op");
    }

private:
    // 必要な優先順位に足りなければ括弧で囲む．
    std::string wrap(const ir::Node* n, int min_prec) const {
        Text t = node(n);
        return (t.prec < min_prec) ? "(" + t.text + ")" : t.text;
    }

    // 左結合の二項演算．右側は同じ順位でも括弧が要る（a-(b-c)）．
    Text binary(const ir::Node* n, const char* op, int prec) const {
        return {wrap(n->a.get(), prec) + op + wrap(n->b.get(), prec + 1), prec};
    }

    Dialect dialect_;
    std::vector<std::string> table_refs_;  // テーブルごとの参照テキスト（変数名かリテラル）
};

}  // namespace

const char* dialect_name(Dialect dialect) {
    return (dialect == Dialect::Js) ? "js" : "c";
}

std::string emit(const ir::Program& program, Dialect dialect) {
    if (!program.root) {
        throw std::invalid_argument("emit: program has no root");
    }
    std::vector<std::size_t> counts(program.tables.size(), 0);
    count_references(program, program.root.get(), counts);

    std::string prefix;
    std::vector<std::string> refs(program.tables.size());
    std::size_t hoisted = 0;
    for (std::size_t i = 0; i < program.tables.size(); ++i) {
        if (counts[i] == 0) {
            continue;  // 使われないテーブルは出さない
        }
        const std::string literal = "\"" + escape(program.tables[i], dialect) + "\"";
        if (dialect == Dialect::Js && counts[i] >= 2) {
            // 未宣言変数への代入（プレイヤーは非 strict で評価する）．毎サンプル代入し直すので状態は持たない．
            // 変数名は s, s1, s2, …（Math のプロパティ名とは衝突しない）．
            const std::string name = (hoisted == 0) ? "s" : "s" + std::to_string(hoisted);
            ++hoisted;
            prefix += name + "=" + literal + ",";
            refs[i] = name;
        } else {
            refs[i] = literal;
        }
    }

    const Emitter emitter(dialect, std::move(refs));
    return prefix + emitter.node(program.root.get()).text;
}

}  // namespace w2b
