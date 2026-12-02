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
//   - 調を推定し，旋律・伴奏・低音の 3 本の流れを選ぶ（distill/voices）．旋律を Ch0，伴奏を Ch1，低音を Ch2 に入れる．
//   - 音量は確かさ（曲全体の大きい所を基準にした割合）の 4 段階．旋律は大きめに，伴奏は音量 2 までにする．
//   - ノイズは高域の雑音の立ち上がり．
//   - 返す楽譜の tick は analysis.tick（式はこの長さで鳴らす）．
Song arrange_chiptune(const Analysis& analysis);

// 音声（モノラル，rate Hz）から楽譜を作る：analyze → arrange_chiptune．
// ステップ 1 つ分に満たない入力，rate や grid.tick が範囲外の場合は std::runtime_error（メッセージは 1 行）．
Song transcribe(std::span<const float> audio, std::uint32_t rate, const Grid& grid);

}  // namespace w2b::distill
