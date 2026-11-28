// SPDX-License-Identifier: GPL-3.0-or-later
// 項目の一覧の画面：カーソル移動，文字の編集，選択肢の切り替え，描画．
// 端末には触らない（キーを受け取って状態を変え，表示する行を返すだけ）ので，そのままテストできる．
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "tui/key.hpp"

namespace w2b::tui {

struct Item {
    enum class Type {
        Text,    // 文字を打ち込む項目
        Choice,  // 決まった選択肢から選ぶ項目
        Toggle,  // はい・いいえ
        Button,  // 押すだけの項目
    };

    Type type = Type::Button;
    std::string id;                    // プログラムから引くための名前
    std::string label;                 // 画面に出す名前
    std::string value;                 // Text：内容．Choice：選んでいる選択肢．Toggle："yes" か "no"
    std::vector<std::string> choices;  // Choice の選択肢
    std::string placeholder;           // Text が空のときに出す説明（例：（自動））

    static Item text(std::string id, std::string label, std::string value = {}, std::string placeholder = {});
    static Item choice(std::string id, std::string label, std::vector<std::string> choices, std::string value);
    static Item toggle(std::string id, std::string label, bool on = false);
    static Item button(std::string id, std::string label);
};

// キーを処理した結果．
enum class Event {
    None,     // 何も起きなかった（カーソル移動，編集中の入力など）
    Changed,  // 項目の値が変わった
    Pressed,  // ボタンが押された（current() がそのボタン）
    Back,     // Esc（編集中でないとき）
    Quit,     // 入力の終わり
};

// 表示する 1 行．
struct Line {
    std::string text;
    bool selected = false;  // カーソルのある行（反転表示にする）
};

class ListView {
public:
    ListView(std::string title, std::vector<Item> items);

    Event handle(const Key& key);

    // 画面全体の行：題名，空行，（本文，空行，）項目，空行，フッター．
    std::vector<Line> lines() const;

    // 本文（題名と項目の間に出す行．実行結果など）．
    void set_body(std::vector<std::string> body) { body_ = std::move(body); }

    // フッター（項目の下に出す行．コマンドの表示，エラー，キーの説明など）．
    void set_footer(std::vector<std::string> footer) { footer_ = std::move(footer); }

    std::size_t cursor() const { return cursor_; }
    void set_cursor(std::size_t index);
    bool editing() const { return editing_; }
    const Item& current() const { return items_[cursor_]; }
    const std::vector<Item>& items() const { return items_; }

    // id で項目の値を読み書きする．無い id は std::out_of_range．
    const std::string& value(std::string_view id) const;
    void set_value(std::string_view id, std::string value);
    bool is_on(std::string_view id) const { return value(id) == "yes"; }

private:
    Item& item(std::string_view id);
    Event edit_key(const Key& key);
    void cycle(Item& item, bool forward);

    std::string title_;
    std::vector<Item> items_;
    std::vector<std::string> body_;
    std::vector<std::string> footer_;
    std::size_t cursor_ = 0;
    bool editing_ = false;
    std::string buffer_;  // 編集中の文字列
};

// 行の並びを，端末に書く文字列にする（画面を消して先頭から描き直す．選んでいる行は反転表示）．
std::string to_screen(const std::vector<Line>& lines);

}  // namespace w2b::tui
