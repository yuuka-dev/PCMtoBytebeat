// SPDX-License-Identifier: GPL-3.0-or-later
// 採譜（チップチューン風の編曲）：解析の結果から，3 声の音程・音量とノイズの音量を決める．
#pragma once

#include <cstdint>
#include <span>

#include "distill/analysis.hpp"
#include "distill/score.hpp"
#include "distill/tempo.hpp"

namespace w2b::distill {

// 解析の結果から楽譜を作る．
//   - 低音は 1 音，上は強い順に 2 音を取り，高いほうを Ch0，低いほうを Ch1 に入れる．
//   - 音量は曲全体の大きい所を基準にした 4 段階．基準の 15 % に満たない音は休符にする．
//   - 返す楽譜の tick は analysis.tick（式はこの長さで鳴らす）．
Song arrange_chiptune(const Analysis& analysis);

// 音声（モノラル，rate Hz）から楽譜を作る：analyze → arrange_chiptune．
// ステップ 1 つ分に満たない入力，rate や grid.tick が範囲外の場合は std::runtime_error（メッセージは 1 行）．
Song transcribe(std::span<const float> audio, std::uint32_t rate, const Grid& grid);

}  // namespace w2b::distill
