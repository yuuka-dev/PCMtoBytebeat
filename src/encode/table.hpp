// SPDX-License-Identifier: GPL-3.0-or-later
// table 方式：量子化済み PCM を文字列リテラルに詰め，t で引く式（IR）を作る．
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>

#include "beat/ir.hpp"

namespace w2b {

// 6bit 値 v（0〜63）を文字コード v + kCharBase に対応させる．範囲は '#'（35）〜 'b'（98）．
// どの連続 64 文字を選んでも `\` と `?` は入るが，35 始まりなら空白と `"` を外せる．
inline constexpr int kCharBase = 35;

// 6bit：1 サンプル = 1 文字．コードが 63 を超えていたら std::invalid_argument．
std::string pack6(std::span<const std::uint8_t> codes);

// 8bit：3 サンプル = 4 文字（24bit を上位から 6bit ずつ．base64 と同じ並び）．
// 端数は 128（無音）で埋める．長さは 4 * ceil(N / 3)．
std::string pack8(std::span<const std::uint8_t> codes);

// コード列を鳴らす式を作る．bits は 6 か 8．
//   loop = false：t が N 以上なら 128（無音）．`t<N?…:128`
//   loop = true ：t % N で繰り返す
// 式は状態を持たない（t だけから計算できる）．コード列が空，bits が不正なら std::invalid_argument．
ir::Program build_table_program(std::span<const std::uint8_t> codes, int bits, bool loop);

// 検証：IR を t = 0..N で評価した出力バイトが，コード列の出力バイトと一致するか調べる．
// t = N では，loop なら先頭のサンプル，そうでなければ 128 を期待する．
// 最初に食い違った t を返す．すべて一致なら nullopt．
std::optional<std::uint64_t> first_mismatch(const ir::Program& program, std::span<const std::uint8_t> codes,
                                            int bits, bool loop);

}  // namespace w2b
