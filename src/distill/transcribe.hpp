// SPDX-License-Identifier: GPL-3.0-or-later
// 採譜：音声をステップの格子で区切り，ステップごとに 3 声の音程・音量とノイズの音量を取り出す．
#pragma once

#include <cstdint>
#include <span>

#include "distill/score.hpp"
#include "distill/tempo.hpp"

namespace w2b::distill {

inline constexpr int kBassNoteCount = 20;    // 低音チャンネル（Ch2）が取る音：0〜19（C2〜G3）
inline constexpr int kUpperLowestNote = 12;  // 上の 2 声（Ch0・Ch1）が取る音：12〜59

// 音声（モノラル，rate Hz）から楽譜を作る．
//   - ステップ k は grid.offset + k·grid.tick から始まる（offset は -tick より大きいこと．入力の外は無音として扱う）．
//     最後の半端なステップと，offset より前は使わない．
//   - 返す楽譜の tick は grid.tick を整数に丸めた値（式はこの長さで鳴らす）．
//   - 低音は 1 音，上は強い順に 2 音を取り，高いほうを Ch0，低いほうを Ch1 に入れる．
//   - 音量は曲全体の大きい所を基準にした 4 段階．基準の 15 % に満たない音は休符にする．
// ステップ 1 つ分に満たない入力，rate や grid.tick が範囲外の場合は std::runtime_error（メッセージは 1 行）．
Song transcribe(std::span<const float> audio, std::uint32_t rate, const Grid& grid);

}  // namespace w2b::distill
