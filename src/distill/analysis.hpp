// SPDX-License-Identifier: GPL-3.0-or-later
// 解析：音声をステップの格子で区切り，ステップごとの特徴量（音の候補と強さ，雑音の量）を取り出す．
//
// ここまでがスタイルに共通の部分．特徴量からどの音をどう鳴らすか（編曲）は，スタイルごとに決める
// （チップチューン風は distill/transcribe，旋律 1 行式は distill/melody，リズム重視は distill/rhythm）．
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "distill/score.hpp"
#include "distill/tempo.hpp"

namespace w2b::distill {

inline constexpr int kBassNoteCount = 20;    // 低音として取る音：0〜19（C2〜G3）
inline constexpr int kUpperLowestNote = 12;  // 上の声として取る音：12〜59
inline constexpr int kUpperCandidates = 4;   // 上の声の候補の数（1 ステップあたり）
inline constexpr int kBassCandidates = 3;    // 低音の候補の数（1 ステップあたり）

// 音の候補．strength が 0 なら「候補なし」．
struct Candidate {
    int note = 0;
    double strength = 0.0;  // 倍音の振幅の重み付き和（低音は基音の山の振幅）
};

// 1 ステップ分の特徴量．
struct StepFeatures {
    Candidate bass;                                 // 低音域のスペクトルの山のうち，十分に強くていちばん低いもの
    std::array<Candidate, kBassCandidates> basses;  // 低音の候補：先頭は bass．残りは，ほかの山を強い順に
    std::array<Candidate, kUpperCandidates> upper;  // 上の声の候補．取った順（1 つ取るたびにスペクトルから引く）
    double noise_energy = 0.0;                      // 高域（サンプルレートの 1/4 以上）の雑音のエネルギーの見積もり
    double low_energy = 0.0;                        // 低域（30〜120 Hz）のエネルギー
    double total_energy = 0.0;                      // 全帯域のエネルギー
};

struct Analysis {
    std::uint32_t rate = 8000;
    std::uint32_t tick = 0;           // 1 ステップのサンプル数（grid.tick を整数に丸めた値）
    std::vector<StepFeatures> steps;
    // 音の強さの基準：各ステップでいちばん強い音の，曲全体での 90 パーセンタイル．
    // 鳴っているステップ（最大の 5 % 以上）だけで数える（曲の大半が無音でも，鳴っている所の大きさが基準になる）．
    double reference = 0.0;
    // エネルギーの基準：total_energy の 90 パーセンタイル（同じく，最大の 0.25 % 以上のステップだけで数える）．
    double total_reference = 0.0;
};

// 音声（モノラル，rate Hz）を解析する．
//   - ステップ k は grid.offset + k·grid.tick から始まる（offset は -tick より大きいこと．入力の外は無音として扱う）．
//     最後の半端なステップと，offset より前は使わない．
//   - 無音の入力では reference が 0 になる（候補はすべて「なし」）．
// ステップ 1 つ分に満たない入力，rate や grid.tick が範囲外の場合は std::runtime_error（メッセージは 1 行）．
Analysis analyze(std::span<const float> audio, std::uint32_t rate, const Grid& grid);

// 先頭 steps ステップだけを取り出す（基準はそのまま）．steps が 0 か，長すぎれば std::invalid_argument．
Analysis first_steps(const Analysis& analysis, std::size_t steps);

// 基準に対する割合 → 音量（0〜3）．steps は音量 1 / 2 / 3 の境．
std::uint8_t quantize_level(double ratio, const std::array<double, 3>& steps);

// エネルギーの列から，ステップごとの立ち上がり（打楽器）の強さを求める．
//   - 立ち上がり = エネルギーが「直前のステップ」と「前後 8 ステップの中央値」の両方を超えて増えた分．
//   - 強さは，曲の中の大きい立ち上がり（95 パーセンタイル，または最大の 1/4）に対する割合（1 を超えることもある）．
//   - floor は基準の下限（打楽器の無い曲で，わずかな揺れを音にしないため）．
std::vector<double> onset_strengths(std::span<const double> energy, double floor);

// onset_strengths を音量（0〜3）にしたもの．境は 0.3 / 0.5 / 0.75．
std::vector<std::uint8_t> onset_levels(std::span<const double> energy, double floor);

}  // namespace w2b::distill
