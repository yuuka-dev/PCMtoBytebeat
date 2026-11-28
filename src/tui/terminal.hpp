// SPDX-License-Identifier: GPL-3.0-or-later
// 端末：キーを 1 つ読む，文字列を書く．メニューはこのインターフェースだけを使う（テストでは偽物に差し替える）．
#pragma once

#include <memory>
#include <string_view>

#include "tui/key.hpp"

namespace w2b::tui {

class Terminal {
public:
    virtual ~Terminal() = default;

    // キーが押されるまで待って返す．入力が終わったら Key::Kind::Eof．
    virtual Key read_key() = 0;

    // UTF-8 の文字列（ANSI エスケープを含む）をそのまま書く．
    virtual void write(std::string_view text) = 0;

    // まだ読んでいないキー入力を捨てる．
    virtual void discard_input() = 0;
};

// 標準入力と標準出力がどちらも端末（対話できる）なら true．
bool stdio_is_interactive();

// 実物の端末を開く：キーを 1 つずつ受け取れる状態にし，代替画面に切り替える．
// 返したオブジェクトを破棄すると，元の状態と元の画面に戻る．
// 端末でない，または必要な機能が無いときは std::runtime_error．
std::unique_ptr<Terminal> open_terminal();

}  // namespace w2b::tui
