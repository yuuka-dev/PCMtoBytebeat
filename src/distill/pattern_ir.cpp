// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/pattern_ir.hpp"

#include <algorithm>
#include <utility>

namespace w2b::distill {

namespace {

constexpr std::size_t kBlock = static_cast<std::size_t>(kPatternSteps);

}  // namespace

std::vector<std::uint8_t> fill_rest_notes(const std::vector<Step>& track) {
    std::vector<std::uint8_t> out(track.size(), 0);
    for (std::size_t begin = 0; begin < track.size(); begin += kBlock) {
        const std::size_t end = std::min(begin + kBlock, track.size());
        std::size_t first = begin;
        while (first < end && track[first].level == 0) {
            ++first;
        }
        if (first == end) {
            continue;
        }
        std::uint8_t current = track[first].note;
        for (std::size_t i = begin; i < end; ++i) {
            if (track[i].level != 0) {
                current = track[i].note;
            }
            out[i] = current;
        }
    }
    return out;
}

ScorePosition score_position(std::uint32_t tick, std::size_t steps, bool loop, int cycle_bits) {
    using namespace ir;
    const double step_length = static_cast<double>(tick);
    const double total = step_length * static_cast<double>(steps);
    ScorePosition at;
    at.time = t();
    // 楽譜の上の位置．ループするなら全体の長さで折り返す（位相は折り返さない t から作る）．
    at.position = loop ? mod(at.time, constant(total)) : at.time;
    at.step = idiv(at.position, constant(step_length));
    at.block = idiv(at.position, constant(step_length * kPatternSteps));
    at.in_block = mod(at.step, constant(kPatternSteps));
    at.reduced = mod(at.time, constant(static_cast<double>(std::uint64_t{1} << cycle_bits)));
    return at;
}

ir::NodePtr pattern_lookup(const ScorePosition& at, std::size_t dictionary_table, std::size_t order_table,
                           int id_chars) {
    using namespace ir;
    const NodePtr base = constant(kValueBase);
    NodePtr pattern;
    if (id_chars == 1) {
        pattern = sub(index(order_table, at.block), base);
    } else {
        const NodePtr high_position = mul(at.block, constant(2));
        const NodePtr high = sub(index(order_table, high_position), base);
        const NodePtr low = sub(index(order_table, add(high_position, constant(1))), base);
        pattern = add(mul(high, constant(static_cast<double>(kMaxPatterns))), low);
    }
    return sub(index(dictionary_table, add(mul(pattern, constant(kPatternSteps)), at.in_block)), base);
}

ir::NodePtr note_phase(const ScorePosition& at, const ir::NodePtr& note, std::size_t tuning_table) {
    using namespace ir;
    const NodePtr increment = index(tuning_table, mod(note, constant(12)));
    return shl(mul(at.reduced, increment), idiv(note, constant(12)));
}

ir::NodePtr noise_bit_node(const ScorePosition& at, std::size_t noise_table) {
    using namespace ir;
    const NodePtr noise_char =
        index(noise_table, idiv(mod(at.time, constant(kNoisePeriod)), constant(kNoiseBitsPerChar)));
    return mod(shr(sub(noise_char, constant(kValueBase)), mod(at.time, constant(kNoiseBitsPerChar))), constant(2));
}

ir::NodePtr bipolar(ir::NodePtr bit) {
    using namespace ir;
    return sub(mul(std::move(bit), constant(2)), constant(1));
}

}  // namespace w2b::distill
