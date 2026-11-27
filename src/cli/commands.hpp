// SPDX-License-Identifier: GPL-3.0-or-later
// サブコマンドの実体．各モジュールをつなぐだけで，処理そのものは持たない．
#pragma once

#include <cstddef>
#include <iosfwd>

#include "cli/args.hpp"

namespace w2b {

// これを超える式には警告を出す（プレイヤーの URL 共有が壊れる可能性がある．上限値そのものは未検証）．
inline constexpr std::size_t kLargeExpressionBytes = 1024 * 1024;

// 戻り値は終了コード（0 = 成功，1 = 失敗）．失敗時は err に原因を 1 行で出す．

// 入力ファイルの情報を out に出す．
int run_info(const InfoOptions& options, std::ostream& out, std::ostream& err);

// デコード → 切り出し → リサンプル → 量子化 → IR 構築 → 検証 → emit．
// 式はファイル（`-o -` なら out）へ，それ以外の情報は err へ出す．
int run_encode(const EncodeOptions& options, std::ostream& out, std::ostream& err);

}  // namespace w2b
