// SPDX-License-Identifier: GPL-3.0-or-later
// 楽譜を，パターン辞書 + 4ch シンセの式（IR）にする．
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "beat/ir.hpp"
#include "distill/pattern.hpp"
#include "distill/score.hpp"

namespace w2b::distill {

struct Distilled {
    ir::Program program;
    Song song;                                        // 辞書にまとめた後の（式が実際に鳴らす）楽譜
    std::array<PatternSet, kPitchedChannels> notes;   // チャンネルごとの音程の辞書
    PatternSet levels;                                // 音量の辞書（3 声 + ノイズで共通）
    std::size_t changed = 0;                          // 入力の楽譜から変わったステップ数（チャンネルごとに数える）
};

// 楽譜から式を作る．式は状態を持たない（t だけから計算できる）．
//   loop = false：最後のステップの後は 128（無音）．`t<N?…:128`
//   loop = true ：先頭に戻って繰り返す
// tolerance はパターンをまとめるときの許容誤差（0〜8．0 なら楽譜は変わらない）．
// 辞書が 92 パターンを超えたら，並び順のパターン番号を 2 文字にする（8464 パターンまで）．
// 楽譜が壊れていれば std::invalid_argument．
Distilled build_synth_program(const Song& song, int tolerance, bool loop);

// 検証：IR を t = 0..(全サンプル数 + 1 ステップ) で評価した出力バイトが，参照シンセと一致するか調べる．
// 最初に食い違った t を返す．すべて一致なら nullopt．
std::optional<std::uint64_t> first_mismatch(const ir::Program& program, const Song& song, bool loop);

}  // namespace w2b::distill
