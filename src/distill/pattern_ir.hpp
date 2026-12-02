// SPDX-License-Identifier: GPL-3.0-or-later
// パターン辞書で鳴らすシンセの式（IR）に共通の部品．チップチューン風（synth）とリズム重視（rhythm）で使う．
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "beat/ir.hpp"
#include "distill/pattern.hpp"
#include "distill/score.hpp"

namespace w2b::distill {

// 休符を「同じブロックの中の音」で埋めた音程の列．
//   先頭の休符はブロックで最初に鳴る音，それ以降の休符は直前に鳴った音．全部が休符のブロックは 0．
// 休符の音程は鳴らないので何でもよい．前のブロックに左右されない決め方にしておくと，
// 休符の位置だけが違うブロックが同じパターンにまとまる．
std::vector<std::uint8_t> fill_rest_notes(const std::vector<Step>& track);

// 式の中の「いまの位置」．どれも t から作る部分式で，複数の声部で共有する．
struct ScorePosition {
    ir::NodePtr time;      // t
    ir::NodePtr position;  // 楽譜の上の位置（ループするなら t % 全体の長さ）
    ir::NodePtr step;      // ステップ番号
    ir::NodePtr block;     // ブロック番号（8 ステップ単位）
    ir::NodePtr in_block;  // ブロックの中のステップ（0〜7）
    ir::NodePtr reduced;   // t % 2^cycle_bits（位相の計算用．2^26 未満に収まり，JS でも C の int でも同じ値になる）
};
ScorePosition score_position(std::uint32_t tick, std::size_t steps, bool loop, int cycle_bits);

// 辞書[パターン番号 * 8 + step % 8] - 35．
//   パターン番号 = 並び順[block] - 35                                         （1 文字のとき）
//                = (並び順[block*2] - 35) * 92 + 並び順[block*2 + 1] - 35     （2 文字のとき）
ir::NodePtr pattern_lookup(const ScorePosition& at, std::size_t dictionary_table, std::size_t order_table,
                           int id_chars);

// 音 note の位相：(t % 2^K) * 増分[note % 12] << (note / 12 | 0)．1 周期 = 2^K．
ir::NodePtr note_phase(const ScorePosition& at, const ir::NodePtr& note, std::size_t tuning_table);

// ノイズのビット（0 / 1）：乱数テーブルの (t % 768 / 6 | 0) 文字目の，下から t % 6 ビット目．
ir::NodePtr noise_bit_node(const ScorePosition& at, std::size_t noise_table);

// 0 / 1 のビットを -1 / +1 にする．
ir::NodePtr bipolar(ir::NodePtr bit);

}  // namespace w2b::distill
