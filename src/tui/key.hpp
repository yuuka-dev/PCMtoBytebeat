// SPDX-License-Identifier: GPL-3.0-or-later
// メニュー画面が受け取るキー．
#pragma once

#include <string>
#include <utility>

namespace w2b::tui {

struct Key {
    enum class Kind {
        Char,       // 文字（text に UTF-8 で 1 文字ぶん）
        Enter,
        Escape,
        Up,
        Down,
        Left,
        Right,
        Backspace,
        Delete,
        Home,
        End,
        Tab,
        Eof,        // 入力の終わり（Ctrl+C，Ctrl+D，端末が閉じた）
    };

    Kind kind = Kind::Eof;
    std::string text;  // Char のときだけ使う

    static Key character(std::string utf8) { return Key{Kind::Char, std::move(utf8)}; }
    static Key of(Kind kind) { return Key{kind, {}}; }
};

}  // namespace w2b::tui
