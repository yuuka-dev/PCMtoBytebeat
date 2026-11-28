// SPDX-License-Identifier: GPL-3.0-or-later
#include "encode/table.hpp"

#include <stdexcept>

#include "audio/quantize.hpp"

namespace w2b {

namespace {

constexpr std::uint8_t kSilence8 = 128;

char to_char(std::uint32_t six_bits) {
    return static_cast<char>(kCharBase + static_cast<int>(six_bits & 0x3FU));
}

}  // namespace

std::string pack6(std::span<const std::uint8_t> codes) {
    std::string out;
    out.reserve(codes.size());
    for (const std::uint8_t code : codes) {
        if (code > 63) {
            throw std::invalid_argument("pack6: code is out of range (0..63)");
        }
        out += to_char(code);
    }
    return out;
}

std::string pack8(std::span<const std::uint8_t> codes) {
    std::string out;
    out.reserve((codes.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < codes.size(); i += 3) {
        const std::uint32_t b0 = codes[i];
        const std::uint32_t b1 = (i + 1 < codes.size()) ? codes[i + 1] : kSilence8;
        const std::uint32_t b2 = (i + 2 < codes.size()) ? codes[i + 2] : kSilence8;
        const std::uint32_t word = (b0 << 16) | (b1 << 8) | b2;
        out += to_char(word >> 18);
        out += to_char(word >> 12);
        out += to_char(word >> 6);
        out += to_char(word);
    }
    return out;
}

ir::Program build_table_program(std::span<const std::uint8_t> codes, int bits, bool loop) {
    using namespace ir;
    if (bits != 6 && bits != 8) {
        throw std::invalid_argument("bits must be 6 or 8");
    }
    if (codes.empty()) {
        throw std::invalid_argument("cannot build an expression from zero samples");
    }
    const NodePtr n = constant(static_cast<double>(codes.size()));
    // サンプル位置．ループするなら t % N．
    const NodePtr pos = loop ? mod(t(), n) : t();

    Program program;
    NodePtr body;
    if (bits == 6) {
        // (c - 35) << 2
        program.tables.push_back(pack6(codes));
        body = shl(sub(index(0, pos), constant(kCharBase)), constant(2));
    } else {
        // k = pos % 3，文字位置 i = pos + (pos / 3 | 0) として
        //   ((v[i] << 6 | v[i+1]) >> (4 - 2k)) & 255
        // v = c - 35 なので (c[i] - 35) * 64 + (c[i+1] - 35) = c[i] * 64 + c[i+1] - 65 * 35．
        // 末尾の & 255 はプレイヤー（& 255）と putchar に任せる．
        program.tables.push_back(pack8(codes));
        const NodePtr i = add(pos, idiv(pos, constant(3)));
        const NodePtr pair = sub(add(mul(index(0, i), constant(64)), index(0, add(i, constant(1)))),
                                 constant(65 * kCharBase));
        body = shr(pair, sub(constant(4), mul(mod(pos, constant(3)), constant(2))));
    }
    // ループしないときは，範囲外を引かせない（JS は NaN，C は未定義動作になる）．
    program.root = loop ? body : cond(lt(t(), n), body, constant(kSilence8));
    return program;
}

std::optional<std::uint64_t> first_mismatch(const ir::Program& program, std::span<const std::uint8_t> codes,
                                            int bits, bool loop) {
    const std::uint64_t n = codes.size();
    for (std::uint64_t t = 0; t < n; ++t) {
        const std::uint8_t expected = output_byte_of(codes[static_cast<std::size_t>(t)], bits);
        if (ir::output_byte(ir::eval(program, static_cast<double>(t))) != expected) {
            return t;
        }
    }
    if (n > 0) {
        const std::uint8_t expected = loop ? output_byte_of(codes[0], bits) : kSilence8;
        if (ir::output_byte(ir::eval(program, static_cast<double>(n))) != expected) {
            return n;
        }
    }
    return std::nullopt;
}

}  // namespace w2b
