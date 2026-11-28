// SPDX-License-Identifier: GPL-3.0-or-later
#include "tui/list_view.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

#include "tui/text.hpp"

namespace w2b::tui {

Item Item::text(std::string id, std::string label, std::string value, std::string placeholder) {
    Item item;
    item.type = Type::Text;
    item.id = std::move(id);
    item.label = std::move(label);
    item.value = std::move(value);
    item.placeholder = std::move(placeholder);
    return item;
}

Item Item::choice(std::string id, std::string label, std::vector<std::string> choices, std::string value) {
    Item item;
    item.type = Type::Choice;
    item.id = std::move(id);
    item.label = std::move(label);
    item.choices = std::move(choices);
    item.value = std::move(value);
    return item;
}

Item Item::toggle(std::string id, std::string label, bool on) {
    Item item;
    item.type = Type::Toggle;
    item.id = std::move(id);
    item.label = std::move(label);
    item.value = on ? "yes" : "no";
    return item;
}

Item Item::button(std::string id, std::string label) {
    Item item;
    item.type = Type::Button;
    item.id = std::move(id);
    item.label = std::move(label);
    return item;
}

ListView::ListView(std::string title, std::vector<Item> items) : title_(std::move(title)), items_(std::move(items)) {
    if (items_.empty()) {
        throw std::invalid_argument("ListView: there are no items");
    }
}

void ListView::set_cursor(std::size_t index) {
    if (index >= items_.size()) {
        throw std::out_of_range("ListView: cursor is out of range");
    }
    cursor_ = index;
    editing_ = false;
}

Item& ListView::item(std::string_view id) {
    for (Item& candidate : items_) {
        if (candidate.id == id) {
            return candidate;
        }
    }
    throw std::out_of_range("ListView: no such item");
}

const std::string& ListView::value(std::string_view id) const {
    for (const Item& candidate : items_) {
        if (candidate.id == id) {
            return candidate.value;
        }
    }
    throw std::out_of_range("ListView: no such item");
}

void ListView::set_value(std::string_view id, std::string value) {
    item(id).value = std::move(value);
}

void ListView::cycle(Item& target, bool forward) {
    if (target.type == Item::Type::Toggle) {
        target.value = (target.value == "yes") ? "no" : "yes";
        return;
    }
    if (target.choices.empty()) {
        return;
    }
    const auto found = std::find(target.choices.begin(), target.choices.end(), target.value);
    const std::size_t count = target.choices.size();
    const std::size_t index = (found == target.choices.end())
                                  ? 0
                                  : static_cast<std::size_t>(found - target.choices.begin());
    target.value = target.choices[forward ? (index + 1) % count : (index + count - 1) % count];
}

Event ListView::edit_key(const Key& key) {
    using K = Key::Kind;
    Item& target = items_[cursor_];
    const auto commit = [&] {
        editing_ = false;
        target.value = trim_path(buffer_);
    };
    switch (key.kind) {
        case K::Char:
            buffer_ += key.text;
            return Event::None;
        case K::Backspace:
            pop_last_character(buffer_);
            return Event::None;
        case K::Delete:
            buffer_.clear();
            return Event::None;
        case K::Escape:
            editing_ = false;
            return Event::None;
        case K::Enter:
        case K::Tab:
            commit();
            return Event::Changed;
        case K::Up:
            commit();
            cursor_ = (cursor_ + items_.size() - 1) % items_.size();
            return Event::Changed;
        case K::Down:
            commit();
            cursor_ = (cursor_ + 1) % items_.size();
            return Event::Changed;
        case K::Eof:
            editing_ = false;
            return Event::Quit;
        default:
            return Event::None;
    }
}

Event ListView::handle(const Key& key) {
    using K = Key::Kind;
    if (editing_) {
        return edit_key(key);
    }
    Item& target = items_[cursor_];
    const bool switchable = target.type == Item::Type::Choice || target.type == Item::Type::Toggle;
    switch (key.kind) {
        case K::Up:
            cursor_ = (cursor_ + items_.size() - 1) % items_.size();
            return Event::None;
        case K::Down:
        case K::Tab:
            cursor_ = (cursor_ + 1) % items_.size();
            return Event::None;
        case K::Home:
            cursor_ = 0;
            return Event::None;
        case K::End:
            cursor_ = items_.size() - 1;
            return Event::None;
        case K::Left:
        case K::Right:
            if (switchable) {
                cycle(target, key.kind == K::Right);
                return Event::Changed;
            }
            return Event::None;
        case K::Enter:
            if (target.type == Item::Type::Button) {
                return Event::Pressed;
            }
            if (switchable) {
                cycle(target, true);
                return Event::Changed;
            }
            editing_ = true;
            buffer_ = target.value;
            return Event::None;
        case K::Char:
            if (switchable && key.text == " ") {
                cycle(target, true);
                return Event::Changed;
            }
            if (target.type == Item::Type::Text) {
                // そのまま打ち始めたら，内容を置き換える（パスの貼り付けやドロップを想定）．
                editing_ = true;
                buffer_ = key.text;
            }
            return Event::None;
        case K::Escape:
            return Event::Back;
        case K::Eof:
            return Event::Quit;
        default:
            return Event::None;
    }
}

std::vector<Line> ListView::lines() const {
    // ラベルの幅をそろえる（ボタンは除く）．
    std::size_t label_width = 0;
    for (const Item& candidate : items_) {
        if (candidate.type != Item::Type::Button) {
            label_width = std::max(label_width, display_width(candidate.label));
        }
    }

    std::vector<Line> out;
    out.push_back({title_, false});
    out.push_back({"", false});
    if (!body_.empty()) {
        for (const std::string& line : body_) {
            out.push_back({line, false});
        }
        out.push_back({"", false});
    }
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const Item& candidate = items_[i];
        const bool selected = (i == cursor_);
        std::string text = selected ? "> " : "  ";
        if (candidate.type == Item::Type::Button) {
            text += candidate.label;
        } else {
            text += pad_right(candidate.label, label_width) + " : ";
            if (selected && editing_) {
                text += buffer_ + "_";
            } else if (candidate.type == Item::Type::Toggle) {
                text += (candidate.value == "yes") ? "はい" : "いいえ";
            } else if (candidate.value.empty()) {
                text += candidate.placeholder;
            } else {
                text += candidate.value;
            }
        }
        out.push_back({std::move(text), selected});
    }
    out.push_back({"", false});
    for (const std::string& line : footer_) {
        out.push_back({line, false});
    }
    return out;
}

std::string to_screen(const std::vector<Line>& lines) {
    std::string out = "\x1b[H\x1b[J";  // カーソルを左上へ，そこから下を消す
    for (const Line& line : lines) {
        // 行の中身（ファイル名や実行結果を含む）の制御文字は無害にする．エスケープはここで付けるものだけ．
        const std::string text = printable(line.text);
        if (line.selected) {
            out += "\x1b[7m" + text + "\x1b[0m";
        } else {
            out += text;
        }
        out += "\r\n";
    }
    return out;
}

}  // namespace w2b::tui
