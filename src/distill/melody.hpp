// SPDX-License-Identifier: GPL-3.0-or-later
// スタイル「melody」：旋律だけの 1 行式．
//
//   out = t % 2^(S+8) * M[t / N | 0] >> S         （プレイヤーが下位 8 ビットを取るので，のこぎり波になる）
//
// 表 M の文字コードがそのまま「乗数」（音の高さ）で，古典的な Bytebeat の `t*"…"[t>>k]` と同じ形．
// 乗数に使えるのは印字可能な文字コード 36〜126 だけなので，音域は 2 オクターブ弱．
// 外れた音は 1 オクターブ単位で音域の中に寄せる．乗数は整数なので，低い音ほど音程が粗い（最大で約 24 セント）．
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "beat/ir.hpp"
#include "distill/analysis.hpp"

namespace w2b::distill {

inline constexpr int kMelodyRest = 35;           // 表の文字 '#'：休符（128 を出す）
inline constexpr int kMelodyMinMultiplier = 36;  // 乗数の範囲（文字コードそのまま）
inline constexpr int kMelodyMaxMultiplier = 126;
inline constexpr int kMelodyMaxShift = 10;

struct MelodyLine {
    std::uint32_t rate = 8000;
    std::uint32_t tick = 0;                 // 1 ステップのサンプル数
    int shift = 2;                          // 式の S．乗数 m の音の周波数は m × rate / 2^(S+8)
    std::vector<std::uint8_t> multipliers;  // ステップごと．kMelodyRest なら休符，そうでなければ 36〜126

    // ここから下は報告用（式には影響しない）．
    std::size_t moved = 0;                  // 音域に入らず，オクターブを移したステップの数
    double worst_cents = 0.0;               // 平均律からのずれの最大値（セント．オクターブを移した後の音に対して）
};

// 解析の結果から旋律（distill/voices の lead）を取り出し，乗数の列にする．
// S は，オクターブを移さずに入るステップがいちばん多くなる値を選ぶ（同数なら音程が細かく刻めるほう）．
MelodyLine arrange_melody(const Analysis& analysis);

// 旋律の検査．壊れていれば std::invalid_argument．問題なければステップ数を返す．
std::size_t step_count(const MelodyLine& line);

// 乗数 multiplier の音が鳴る周波数（Hz）．
double melody_frequency(const MelodyLine& line, int multiplier);

// 式（IR）を作る．loop が false なら，最後のステップの後は 128．
ir::Program build_melody_program(const MelodyLine& line, bool loop);

// 参照シンセ：時刻 t の出力バイト（式を素直に書いたもの）．line は step_count で検査済みであること
// （毎サンプル呼ぶので，ここでは検査しない．ステップが無ければ 128）．
std::uint8_t melody_byte(const MelodyLine& line, std::uint64_t t, bool loop);

}  // namespace w2b::distill
