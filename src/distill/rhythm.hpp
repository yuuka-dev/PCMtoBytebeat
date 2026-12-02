// SPDX-License-Identifier: GPL-3.0-or-later
// スタイル「rhythm」：打楽器（キック・スネア・ハイハット）とベースだけの式．
//
// 打楽器は 1 ステップの中で鳴り終わる音にしてある（式は状態を持てないので，ステップの中の位置 u = t % N だけから作る）．
//   キック：(C / (u + A) | 0) % 2 の矩形波．u が進むほど位相の進みが遅くなるので，高さが急に下がる「ドン」になる
//   スネア：ノイズを，ステップの終わりに向けて直線で小さくする
//   ハット：ノイズを，ステップの最初の 1/4 だけ鳴らす
//   ベース：矩形波（音程と音量はパターン辞書から引く）
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "beat/ir.hpp"
#include "distill/analysis.hpp"
#include "distill/pattern.hpp"
#include "distill/score.hpp"

namespace w2b::distill {

// ミキサーの定数．合計の振幅は 3 × (13 + 14 + 10 + 5) = 126 で，出力は 2〜254 に収まる．
inline constexpr int kRhythmBassGain = 13;
inline constexpr int kRhythmKickGain = 14;
inline constexpr int kRhythmSnareGain = 10;
inline constexpr int kRhythmHatGain = 5;

struct RhythmScore {
    std::uint32_t rate = 8000;
    std::uint32_t tick = 0;           // 1 ステップのサンプル数
    std::vector<Step> bass;           // 音程 0〜59，音量 0〜3（0 のとき音程は 0）
    std::vector<std::uint8_t> kick;   // 音量 0〜3．長さはどれも bass と同じ
    std::vector<std::uint8_t> snare;
    std::vector<std::uint8_t> hat;
};

// 解析の結果からリズムの楽譜を作る．
//   キック：低域（30〜120 Hz）のエネルギーの立ち上がり
//   スネア：高域の雑音の大きい立ち上がり．ハット：小さい立ち上がり
//   ベース：distill/voices の低音．音量は大きめに見積もる
RhythmScore arrange_rhythm(const Analysis& analysis);

// 楽譜の検査．壊れていれば std::invalid_argument．問題なければステップ数を返す．
std::size_t step_count(const RhythmScore& score);

struct RhythmBuilt {
    ir::Program program;
    RhythmScore score;        // 辞書にまとめた後の（式が実際に鳴らす）楽譜
    PatternSet notes;         // ベースの音程の辞書
    PatternSet levels;        // 音量の辞書（ベース・キック・スネア・ハットで共通）
    std::size_t changed = 0;  // 入力の楽譜から変わったステップ数（トラックごとに数える）
};

// 楽譜から式を作る．tolerance はパターンをまとめるときの許容誤差（0〜8）．
// loop が false なら，最後のステップの後は 128．
RhythmBuilt build_rhythm_program(const RhythmScore& score, int tolerance, bool loop);

// 参照シンセ．楽譜を保持しない（score は RhythmSynth より長く生きていること）．
class RhythmSynth {
public:
    explicit RhythmSynth(const RhythmScore& score);
    RhythmSynth(RhythmScore&&) = delete;  // 一時オブジェクトへの参照を持たせない

    // 時刻 t の出力バイト．loop が false なら，最後のステップの後は 128．
    std::uint8_t byte(std::uint64_t t, bool loop) const;

    std::uint64_t total_samples() const { return total_; }

private:
    const RhythmScore& score_;
    Tuning tuning_;
    std::uint64_t total_ = 0;   // tick × ステップ数
    std::uint64_t kick_scale_;  // キックの式の C
    std::uint64_t kick_offset_; // キックの式の A
    std::uint64_t hat_length_;  // ハットが鳴るサンプル数（ステップの 1/4）
};

}  // namespace w2b::distill
