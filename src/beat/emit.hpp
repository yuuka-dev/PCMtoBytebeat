// SPDX-License-Identifier: GPL-3.0-or-later
// IR を式テキストにする（js / c 方言）．
#pragma once

#include <string>

#include "beat/ir.hpp"

namespace w2b {

enum class Dialect {
    Js,  // "…".charCodeAt(i)．Dollchan 系プレイヤー向け
    C,   // "…"[i]．main(t){for(;;t++)putchar(式);} に貼れる
};

// 表示用の方言名（"js" / "c"）．
const char* dialect_name(Dialect dialect);

// IR を式テキストにする．
// - 括弧は優先順位と結合性から最小限に付ける．
// - js 方言で同じテーブルを 2 回以上引くときは，先頭に `s="…",` を 1 回出して使い回す．
//   c 方言は式の中で変数を宣言できないので，毎回リテラルを埋め込む．
// - 文字列は `\` と `"` をエスケープする．c 方言ではトライグラフ（`??x`）にならないよう，
//   直前が `?` の `?` を `\?` にする．
// 壊れた IR，印字可能 ASCII 以外を含むテーブル，整数でない定数は std::invalid_argument．
std::string emit(const ir::Program& program, Dialect dialect);

}  // namespace w2b
