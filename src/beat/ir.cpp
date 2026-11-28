// SPDX-License-Identifier: GPL-3.0-or-later
#include "beat/ir.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace w2b::ir {

namespace {

NodePtr make_binary(Op op, NodePtr a, NodePtr b) {
    if (!a || !b) {
        throw std::invalid_argument("IR: operand is null");
    }
    auto node = std::make_shared<Node>();
    node->op = op;
    node->a = std::move(a);
    node->b = std::move(b);
    return node;
}

// 注：ここでの「評価」は自前の AST を再帰でたどって数値を計算するだけで，
// 文字列をコードとして実行するものではない（外部入力のコード実行は無い）．
double eval_node(const Program& program, const Node* node, double t) {
    if (node == nullptr) {
        throw std::invalid_argument("IR: node is null");
    }
    switch (node->op) {
        case Op::Const:
            return node->value;
        case Op::T:
            return t;
        case Op::Add:
            return eval_node(program, node->a.get(), t) + eval_node(program, node->b.get(), t);
        case Op::Sub:
            return eval_node(program, node->a.get(), t) - eval_node(program, node->b.get(), t);
        case Op::Mul:
            return eval_node(program, node->a.get(), t) * eval_node(program, node->b.get(), t);
        case Op::IDiv: {
            const double a = eval_node(program, node->a.get(), t);
            const double b = eval_node(program, node->b.get(), t);
            if (b == 0.0) {
                return 0.0;  // JS：x / 0 は ±inf か NaN で，| 0 すると 0
            }
            return static_cast<double>(to_int32(a / b));
        }
        case Op::Mod:
            return std::fmod(eval_node(program, node->a.get(), t), eval_node(program, node->b.get(), t));
        case Op::Shl: {
            const std::uint32_t a = static_cast<std::uint32_t>(to_int32(eval_node(program, node->a.get(), t)));
            const std::uint32_t n = static_cast<std::uint32_t>(to_int32(eval_node(program, node->b.get(), t))) & 31U;
            return static_cast<double>(static_cast<std::int32_t>(a << n));
        }
        case Op::Shr: {
            const std::int32_t a = to_int32(eval_node(program, node->a.get(), t));
            const std::uint32_t n = static_cast<std::uint32_t>(to_int32(eval_node(program, node->b.get(), t))) & 31U;
            return static_cast<double>(a >> n);  // C++20 では符号付きの >> は算術シフト
        }
        case Op::Lt:
            return (eval_node(program, node->a.get(), t) < eval_node(program, node->b.get(), t)) ? 1.0 : 0.0;
        case Op::Cond: {
            const double c = eval_node(program, node->a.get(), t);
            const bool truthy = (c != 0.0) && !std::isnan(c);
            return eval_node(program, truthy ? node->b.get() : node->c.get(), t);
        }
        case Op::Index: {
            if (node->table >= program.tables.size()) {
                throw std::invalid_argument("IR: table index is out of range");
            }
            const std::string& table = program.tables[node->table];
            // JS の charCodeAt：位置は 0 方向へ切り捨て，NaN は 0 として扱う．
            double pos = eval_node(program, node->a.get(), t);
            pos = std::isnan(pos) ? 0.0 : std::trunc(pos);
            if (pos < 0.0 || pos >= static_cast<double>(table.size())) {
                return std::nan("");
            }
            return static_cast<double>(static_cast<unsigned char>(table[static_cast<std::size_t>(pos)]));
        }
    }
    throw std::invalid_argument("IR: unknown op");
}

}  // namespace

NodePtr constant(double value) {
    auto node = std::make_shared<Node>();
    node->op = Op::Const;
    node->value = value;
    return node;
}

NodePtr t() {
    auto node = std::make_shared<Node>();
    node->op = Op::T;
    return node;
}

NodePtr add(NodePtr a, NodePtr b) { return make_binary(Op::Add, std::move(a), std::move(b)); }
NodePtr sub(NodePtr a, NodePtr b) { return make_binary(Op::Sub, std::move(a), std::move(b)); }
NodePtr mul(NodePtr a, NodePtr b) { return make_binary(Op::Mul, std::move(a), std::move(b)); }
NodePtr idiv(NodePtr a, NodePtr b) { return make_binary(Op::IDiv, std::move(a), std::move(b)); }
NodePtr mod(NodePtr a, NodePtr b) { return make_binary(Op::Mod, std::move(a), std::move(b)); }
NodePtr shl(NodePtr a, NodePtr b) { return make_binary(Op::Shl, std::move(a), std::move(b)); }
NodePtr shr(NodePtr a, NodePtr b) { return make_binary(Op::Shr, std::move(a), std::move(b)); }
NodePtr lt(NodePtr a, NodePtr b) { return make_binary(Op::Lt, std::move(a), std::move(b)); }

NodePtr cond(NodePtr condition, NodePtr if_true, NodePtr if_false) {
    if (!condition || !if_true || !if_false) {
        throw std::invalid_argument("IR: operand is null");
    }
    auto node = std::make_shared<Node>();
    node->op = Op::Cond;
    node->a = std::move(condition);
    node->b = std::move(if_true);
    node->c = std::move(if_false);
    return node;
}

NodePtr index(std::size_t table, NodePtr position) {
    if (!position) {
        throw std::invalid_argument("IR: operand is null");
    }
    auto node = std::make_shared<Node>();
    node->op = Op::Index;
    node->table = table;
    node->a = std::move(position);
    return node;
}

double eval(const Program& program, double t) {
    return eval_node(program, program.root.get(), t);
}

std::int32_t to_int32(double value) {
    if (!std::isfinite(value)) {
        return 0;
    }
    const double two32 = 4294967296.0;
    double m = std::fmod(std::trunc(value), two32);
    if (m < 0.0) {
        m += two32;
    }
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(m));
}

std::uint8_t output_byte(double value) {
    return static_cast<std::uint8_t>(static_cast<std::uint32_t>(to_int32(value)) & 0xFFU);
}

}  // namespace w2b::ir
