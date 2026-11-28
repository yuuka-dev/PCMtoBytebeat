// SPDX-License-Identifier: GPL-3.0-or-later
// 値の列（音程や音量）を 8 ステップ単位のパターン辞書と並び順に分ける．
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "distill/score.hpp"

namespace w2b::distill {

// パターン番号は並び順の 1 文字（文字コード 35〜126 の 92 通り）で表す．92 を超える辞書は 2 文字（92 進 2 桁）にする．
inline constexpr std::size_t kMaxPatterns = 92;                              // 1 文字で表せるパターン数
inline constexpr std::size_t kMaxWidePatterns = kMaxPatterns * kMaxPatterns; // 2 文字で表せるパターン数
// 辞書に入れられる値の上限（文字コード 126 まで）．
inline constexpr int kMaxPatternValue = 91;

struct PatternSet {
    std::string patterns;             // 8 文字 × パターン数．文字 = 値 + kValueBase
    std::vector<std::string> orders;  // トラックごと．ブロック 1 つにつき id_chars 文字（パターン番号）
    int id_chars = 1;                 // 1：文字 = 番号 + kValueBase．2：上位 = 番号 / 92，下位 = 番号 % 92（それぞれ + kValueBase）
    int tolerance = 0;                // 実際に使った許容誤差（1 ブロックの中で違ってよいステップ数）
    std::size_t changed = 0;          // 近いパターンにまとめたことで値が変わったステップ数

    std::size_t pattern_count() const { return patterns.size() / static_cast<std::size_t>(kPatternSteps); }
};

// tracks（長さはすべて同じで 1 以上）を 8 ステップのブロックに切り，辞書にまとめる．
//   - 端数のブロックは 0 で埋める．
//   - ブロックは先頭のトラックから順に見る．既存のパターンとのハミング距離が tolerance 以下で
//     最小のもの（同点なら先に登録されたもの）があればそれを使い，無ければ新しく登録する．
//   - パターン数が max_patterns を超えたら，tolerance を 1 上げて最初からやり直す．
// トラックが無い・空・長さが違う，値が kMaxPatternValue を超える，tolerance が 0〜8 の外，
// max_patterns が 1〜kMaxWidePatterns の外なら std::invalid_argument．
// 既定の上限は 2 文字で表せる数．1 文字に収めたいときは max_patterns に kMaxPatterns を渡す．
PatternSet compress_patterns(std::span<const std::vector<std::uint8_t>> tracks, int tolerance,
                             std::size_t max_patterns = kMaxWidePatterns);

// 辞書と並び順から，トラックごとの値の列（先頭 steps 個）に戻す．
// 並び順が辞書に無いパターンを指す，steps が並び順より長い，辞書に値にならない文字がある場合は
// std::invalid_argument．
std::vector<std::vector<std::uint8_t>> expand_patterns(const PatternSet& set, std::size_t steps);

}  // namespace w2b::distill
