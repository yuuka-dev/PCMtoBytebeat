// SPDX-License-Identifier: GPL-3.0-or-later
// 楽譜の繰り返し周期の検出．
#pragma once

#include <cstddef>
#include <optional>

#include "distill/score.hpp"

namespace w2b::distill {

inline constexpr std::size_t kMinLoopSteps = 16;    // これより短い周期は探さない
inline constexpr double kMaxLoopMismatch = 0.3;     // 食い違いの割合がこれ以下なら繰り返しとみなす

struct LoopPoint {
    std::size_t steps = 0;   // 周期（ステップ数）
    double mismatch = 0.0;   // ステップ k と k + 周期 で食い違った割合（0〜1）
};

// 曲全体が一定の周期で繰り返しているか調べる．
//   - 周期 P（kMinLoopSteps 〜 全体の半分）ごとに，3 声について「ステップ k と k+P で，鳴っているかどうか・音程が
//     違う」割合を数える（どちらも休符の組は数えない）．
//   - いちばん小さい割合が kMaxLoopMismatch 以下なら繰り返しとみなし，それに近い（差 0.02 以内）候補のうち
//     いちばん短い周期を返す（2 周ぶん・3 周ぶんの周期を選ばないため）．
// 見つからなければ nullopt．
std::optional<LoopPoint> find_loop(const Song& song);

// 楽譜の先頭 steps ステップだけを取り出す．steps が 0 か，楽譜より長ければ std::invalid_argument．
Song first_steps(const Song& song, std::size_t steps);

}  // namespace w2b::distill
