// SPDX-License-Identifier: GPL-3.0-or-later
// テンポと，ステップ（16 分音符）の位置の推定．テンポが一定の曲だけを想定する．
#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace w2b::distill {

inline constexpr int kStepsPerBeat = 4;      // 1 拍 = 4 ステップ
inline constexpr double kMinBpm = 70.0;      // 自動推定で探す範囲
inline constexpr double kMaxBpm = 180.0;

// ステップの格子．サンプル単位（小数）．ステップ k は offset + k·tick から始まる．
struct Grid {
    double tick = 0.0;    // 1 ステップのサンプル数
    double offset = 0.0;  // 最初のステップの位置（0 以上 tick 未満）
};

struct Tempo {
    double bpm = 0.0;
    Grid grid;
    bool estimated = false;  // bpm を推定したなら true（与えられた値を使ったなら false）
};

// 音の立ち上がり（オンセット）の強さから，テンポとステップの位置を求める．
//   bpm が与えられていれば，テンポはその値を使い，位置だけを求める．
//   無ければ kMinBpm〜kMaxBpm で推定する（倍・半分・1.5 倍のテンポを選ぶことがある）．
// 入力が 1 秒未満，無音，bpm が正でない場合は std::runtime_error（メッセージは 1 行）．
Tempo estimate_tempo(std::span<const float> audio, std::uint32_t rate, std::optional<double> bpm);

}  // namespace w2b::distill
