// SPDX-License-Identifier: GPL-3.0-or-later
#include "render/render.hpp"

#include <cmath>

namespace w2b {

std::vector<std::uint8_t> render_bytes(const ir::Program& program, std::uint64_t count) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(count));
    for (std::size_t t = 0; t < out.size(); ++t) {
        out[t] = ir::output_byte(ir::eval(program, static_cast<double>(t)));
    }
    return out;
}

std::optional<std::uint64_t> guarded_length(const ir::Program& program) {
    constexpr double kMaxExactInteger = 9007199254740992.0;  // 2^53

    const ir::Node* root = program.root.get();
    if (root == nullptr || root->op != ir::Op::Cond) {
        return std::nullopt;
    }
    const ir::Node* guard = root->a.get();
    if (guard == nullptr || guard->op != ir::Op::Lt || !guard->a || !guard->b) {
        return std::nullopt;
    }
    if (guard->a->op != ir::Op::T || guard->b->op != ir::Op::Const) {
        return std::nullopt;
    }
    const double n = guard->b->value;
    if (!(n >= 1.0) || n > kMaxExactInteger || n != std::trunc(n)) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(n);
}

}  // namespace w2b
