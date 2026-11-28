// SPDX-License-Identifier: GPL-3.0-or-later
// 画面に出す文字列（UTF-8）の小さな道具．
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace w2b::tui {

// 端末での表示幅（桁数）．ASCII などは 1，日本語などの全角文字は 2 と数える．壊れた UTF-8 のバイトは 1．
std::size_t display_width(std::string_view utf8);

// 末尾の 1 文字（UTF-8 の 1 コードポイント）を取り除く．空なら何もしない．
void pop_last_character(std::string& utf8);

// 表示幅が width になるまで右に空白を足す（すでに width 以上なら何もしない）．
std::string pad_right(std::string_view utf8, std::size_t width);

// 画面に出してよい形にする：制御文字（C0，DEL，C1）を `?` に置き換える．
// ファイル名やエラーメッセージに紛れた ESC などを，端末の制御列として実行させないためのもの．
std::string printable(std::string_view utf8);

// 前後の空白と，全体を囲む `"` を取り除く（端末にファイルをドロップすると，空白を含むパスは `"` で囲まれる）．
std::string trim_path(std::string_view text);

}  // namespace w2b::tui
