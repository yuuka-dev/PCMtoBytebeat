// SPDX-License-Identifier: GPL-3.0-or-later
// 式（IR）を評価して，プレイヤーが鳴らすバイト列にする．
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "beat/ir.hpp"

namespace w2b {

// t = 0..count-1 の出力バイト（Bytebeat モード：ToInt32(値) & 255）．評価は JS 意味論．
std::vector<std::uint8_t> render_bytes(const ir::Program& program, std::uint64_t count);

// 式の根が `t<N?a:b`（N は 1 以上の整数の定数）なら N を返す．
// 非ループの table 式はこの形なので，書き出すサンプル数の既定値に使う．
std::optional<std::uint64_t> guarded_length(const ir::Program& program);

}  // namespace w2b
