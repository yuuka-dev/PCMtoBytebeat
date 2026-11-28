// SPDX-License-Identifier: GPL-3.0-or-later
#include "tui/text.hpp"

#include <cstdint>

namespace w2b::tui {

namespace {

// 先頭バイトから，その文字のバイト数を返す（壊れていれば 1）．
std::size_t sequence_length(unsigned char lead) {
    if (lead < 0x80) {
        return 1;
    }
    if ((lead & 0xE0) == 0xC0) {
        return 2;
    }
    if ((lead & 0xF0) == 0xE0) {
        return 3;
    }
    if ((lead & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

bool is_continuation(unsigned char byte) {
    return (byte & 0xC0) == 0x80;
}

// 全角で表示される文字か（East Asian Wide / Fullwidth の主な範囲）．
bool is_wide(std::uint32_t cp) {
    return (cp >= 0x1100 && cp <= 0x115F) ||    // ハングル字母
           (cp >= 0x2E80 && cp <= 0x303E) ||    // CJK 部首，句読点
           (cp >= 0x3041 && cp <= 0x33FF) ||    // ひらがな，カタカナ，CJK 記号
           (cp >= 0x3400 && cp <= 0x4DBF) ||    // CJK 拡張 A
           (cp >= 0x4E00 && cp <= 0x9FFF) ||    // CJK 統合漢字
           (cp >= 0xA000 && cp <= 0xA4CF) ||
           (cp >= 0xAC00 && cp <= 0xD7A3) ||    // ハングル
           (cp >= 0xF900 && cp <= 0xFAFF) ||    // CJK 互換漢字
           (cp >= 0xFE30 && cp <= 0xFE4F) ||
           (cp >= 0xFF00 && cp <= 0xFF60) ||    // 全角英数・記号
           (cp >= 0xFFE0 && cp <= 0xFFE6) ||
           (cp >= 0x1F300 && cp <= 0x1FAFF) ||  // 絵文字
           (cp >= 0x20000 && cp <= 0x3FFFD);    // CJK 拡張 B 以降
}

}  // namespace

std::size_t display_width(std::string_view utf8) {
    std::size_t width = 0;
    for (std::size_t i = 0; i < utf8.size();) {
        const auto lead = static_cast<unsigned char>(utf8[i]);
        std::size_t length = sequence_length(lead);
        // 途中で切れている・続きのバイトでない場合は，1 バイトの文字として数える．
        if (i + length > utf8.size()) {
            length = 1;
        }
        for (std::size_t k = 1; k < length; ++k) {
            if (!is_continuation(static_cast<unsigned char>(utf8[i + k]))) {
                length = 1;
                break;
            }
        }
        std::uint32_t cp = lead;
        if (length == 2) {
            cp = lead & 0x1Fu;
        } else if (length == 3) {
            cp = lead & 0x0Fu;
        } else if (length == 4) {
            cp = lead & 0x07u;
        }
        for (std::size_t k = 1; k < length; ++k) {
            cp = (cp << 6) | (static_cast<unsigned char>(utf8[i + k]) & 0x3Fu);
        }
        width += is_wide(cp) ? 2 : 1;
        i += length;
    }
    return width;
}

void pop_last_character(std::string& utf8) {
    if (utf8.empty()) {
        return;
    }
    std::size_t start = utf8.size() - 1;
    // 続きのバイトをさかのぼって先頭バイトを探す（最大 3 つ）．
    for (int k = 0; k < 3 && start > 0 && is_continuation(static_cast<unsigned char>(utf8[start])); ++k) {
        --start;
    }
    utf8.erase(start);
}

std::string pad_right(std::string_view utf8, std::size_t width) {
    std::string out(utf8);
    const std::size_t current = display_width(utf8);
    if (current < width) {
        out.append(width - current, ' ');
    }
    return out;
}

std::string printable(std::string_view utf8) {
    std::string out;
    out.reserve(utf8.size());
    for (std::size_t i = 0; i < utf8.size(); ++i) {
        const auto byte = static_cast<unsigned char>(utf8[i]);
        if (byte < 0x20 || byte == 0x7F) {
            out += '?';
        } else if (byte == 0xC2 && i + 1 < utf8.size() && static_cast<unsigned char>(utf8[i + 1]) >= 0x80 &&
                   static_cast<unsigned char>(utf8[i + 1]) <= 0x9F) {
            out += '?';  // U+0080〜U+009F（C1 の制御文字）
            ++i;
        } else {
            out += utf8[i];
        }
    }
    return out;
}

std::string trim_path(std::string_view text) {
    const auto is_space = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && is_space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_space(text.back())) {
        text.remove_suffix(1);
    }
    if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
        text.remove_prefix(1);
        text.remove_suffix(1);
    }
    return std::string(text);
}

}  // namespace w2b::tui
