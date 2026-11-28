// SPDX-License-Identifier: GPL-3.0-or-later
// テンポと，ステップ（16 分音符）の位置の推定．テンポが一定の曲だけを想定する．
#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace w2b::distill {

inline constexpr int kStepsPerBeat = 4;      // 1 拍 = 4 ステップ
// 自動推定で探す範囲．ちょうど 1 オクターブにしてあるので，倍・半分のテンポはどちらか一方しか入らない．
// 遅い曲は倍のテンポ（細かい格子）として扱うことになる（式は長くなるが，音は落とさない）．
inline constexpr double kMinBpm = 90.0;
inline constexpr double kMaxBpm = 180.0;

// ステップの格子．サンプル単位（小数）．ステップ k は offset + k·tick から始まる．
struct Grid {
    double tick = 0.0;    // 1 ステップのサンプル数
    double offset = 0.0;  // 最初のステップの位置（-tick/2 以上 tick/2 未満．負なら入力の少し手前から始まる）
};

struct Tempo {
    double bpm = 0.0;
    Grid grid;
    bool estimated = false;  // bpm を推定したなら true（与えられた値を使ったなら false）
};

// 音の立ち上がり（オンセット）の強さから，テンポとステップの位置を求める．
//   bpm が与えられていれば，テンポはその値を使い，位置だけを求める．
//   無ければ kMinBpm〜kMaxBpm で推定する（1.5 倍などのテンポを選ぶことがある）．
// 入力が 1 秒未満，無音，bpm が正でない場合は std::runtime_error（メッセージは 1 行）．
Tempo estimate_tempo(std::span<const float> audio, std::uint32_t rate, std::optional<double> bpm);

}  // namespace w2b::distill
