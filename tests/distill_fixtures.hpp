// SPDX-License-Identifier: GPL-3.0-or-later
// distill のテスト用の楽譜．どれもこのテストのために書いたもの（既存の曲ではない）．
#pragma once

#include <cstddef>
#include <cstdint>

#include "distill/score.hpp"

namespace dfx {

// 全トラックが休符の楽譜．
w2b::distill::Song empty_song(std::size_t steps, std::uint32_t tick, std::uint32_t rate = 8000);

// 3 声 + ノイズ，64 ステップ（16 ステップ × 4 小節．Am - F - C - G）．
//   Ch0：旋律（音 33〜48）．Ch1：分散和音（音 21〜31）．Ch2：低音（音 5〜19）．
//   どのステップでも Ch0 は Ch1 より高い．
w2b::distill::Song fixture_song(std::uint32_t tick, std::uint32_t rate = 8000);

// 乱数の楽譜（シード固定）．全音程・全音量が出る．休符の音程は 0 にそろえてある．
w2b::distill::Song random_song(std::size_t steps, std::uint32_t tick, std::uint32_t seed);

}  // namespace dfx
