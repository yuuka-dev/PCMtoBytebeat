// SPDX-License-Identifier: GPL-3.0-or-later
// 実物の端末．OS ごとに別の実装（Windows：コンソール API，それ以外：termios）．
// 描画はどちらも ANSI エスケープで行う．ここは自動テストできないので，処理は最小限にとどめる．
#include "tui/terminal.hpp"

#include <stdexcept>
#include <string>
#include <utility>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>

#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

namespace w2b::tui {

namespace {

// 代替画面に入ってカーソルを隠す／カーソルを戻して元の画面に戻る．
constexpr std::string_view kEnterScreen = "\x1b[?1049h\x1b[?25l";
constexpr std::string_view kLeaveScreen = "\x1b[?25h\x1b[?1049l";

#if defined(_WIN32)

// コードポイントを UTF-8 にする．
std::string to_utf8(char32_t cp) {
    std::string out;
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    return out;
}

class WindowsTerminal final : public Terminal {
public:
    WindowsTerminal() : in_(GetStdHandle(STD_INPUT_HANDLE)), out_(GetStdHandle(STD_OUTPUT_HANDLE)) {
        if (!GetConsoleMode(in_, &in_mode_) || !GetConsoleMode(out_, &out_mode_)) {
            throw std::runtime_error("the menu needs an interactive terminal");
        }
        // 出力：ANSI エスケープを解釈させる．
        if (!SetConsoleMode(out_, out_mode_ | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
            throw std::runtime_error("this console does not support the menu (no ANSI escape sequences)");
        }
        // 入力：1 行単位の入力とエコーをやめ，Ctrl+C もキーとして受け取る．矢印キーは仮想キーコードで受け取る．
        const DWORD raw = in_mode_ & ~static_cast<DWORD>(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT |
                                                         ENABLE_PROCESSED_INPUT | ENABLE_VIRTUAL_TERMINAL_INPUT);
        if (!SetConsoleMode(in_, raw)) {
            SetConsoleMode(out_, out_mode_);
            throw std::runtime_error("cannot switch the console to key-by-key input");
        }
        write(kEnterScreen);
    }

    ~WindowsTerminal() override {
        write(kLeaveScreen);
        SetConsoleMode(in_, in_mode_);
        SetConsoleMode(out_, out_mode_);
    }

    WindowsTerminal(const WindowsTerminal&) = delete;
    WindowsTerminal& operator=(const WindowsTerminal&) = delete;

    Key read_key() override {
        for (;;) {
            INPUT_RECORD record;
            DWORD count = 0;
            if (!ReadConsoleInputW(in_, &record, 1, &count) || count == 0) {
                return Key::of(Key::Kind::Eof);
            }
            if (record.EventType != KEY_EVENT) {
                continue;
            }
            const KEY_EVENT_RECORD& event = record.Event.KeyEvent;
            // キーを離したイベントは捨てる．ただし Alt + テンキーで入れた文字は，Alt を離したイベントに載って届く．
            const bool alt_code = !event.bKeyDown && event.wVirtualKeyCode == VK_MENU && event.uChar.UnicodeChar != 0;
            if (!event.bKeyDown && !alt_code) {
                continue;
            }
            switch (alt_code ? 0 : event.wVirtualKeyCode) {
                case VK_UP:
                    return Key::of(Key::Kind::Up);
                case VK_DOWN:
                    return Key::of(Key::Kind::Down);
                case VK_LEFT:
                    return Key::of(Key::Kind::Left);
                case VK_RIGHT:
                    return Key::of(Key::Kind::Right);
                case VK_RETURN:
                    return Key::of(Key::Kind::Enter);
                case VK_ESCAPE:
                    return Key::of(Key::Kind::Escape);
                case VK_BACK:
                    return Key::of(Key::Kind::Backspace);
                case VK_DELETE:
                    return Key::of(Key::Kind::Delete);
                case VK_HOME:
                    return Key::of(Key::Kind::Home);
                case VK_END:
                    return Key::of(Key::Kind::End);
                case VK_TAB:
                    return Key::of(Key::Kind::Tab);
                default:
                    break;
            }
            const char32_t unit = event.uChar.UnicodeChar;
            if (unit == 0x03 || unit == 0x04 || unit == 0x1A) {  // Ctrl+C，Ctrl+D，Ctrl+Z
                return Key::of(Key::Kind::Eof);
            }
            if (unit < 0x20 || unit == 0x7F) {
                continue;  // 修飾キーだけ，そのほかの制御文字
            }
            // UTF-16 のサロゲートペア（絵文字など）は 2 回に分かれて届く．
            if (unit >= 0xD800 && unit <= 0xDBFF) {
                high_surrogate_ = unit;
                continue;
            }
            if (unit >= 0xDC00 && unit <= 0xDFFF) {
                if (high_surrogate_ == 0) {
                    continue;
                }
                const char32_t cp = 0x10000 + ((high_surrogate_ - 0xD800) << 10) + (unit - 0xDC00);
                high_surrogate_ = 0;
                return Key::character(to_utf8(cp));
            }
            high_surrogate_ = 0;
            return Key::character(to_utf8(unit));
        }
    }

    void write(std::string_view text) override {
        if (text.empty()) {
            return;
        }
        // コードページに左右されないよう，UTF-16 にしてから書く．
        const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        if (size <= 0) {
            return;
        }
        std::wstring wide(static_cast<std::size_t>(size), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
        DWORD written = 0;
        WriteConsoleW(out_, wide.data(), static_cast<DWORD>(wide.size()), &written, nullptr);
    }

    void discard_input() override {
        FlushConsoleInputBuffer(in_);
        high_surrogate_ = 0;
    }

private:
    HANDLE in_;
    HANDLE out_;
    DWORD in_mode_ = 0;
    DWORD out_mode_ = 0;
    char32_t high_surrogate_ = 0;
};

#else

class PosixTerminal final : public Terminal {
public:
    PosixTerminal() {
        if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO) || tcgetattr(STDIN_FILENO, &saved_) != 0) {
            throw std::runtime_error("the menu needs an interactive terminal");
        }
        // 1 行単位の入力とエコーをやめ，Ctrl+C もキーとして受け取る．
        termios raw = saved_;
        raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | ISIG | IEXTEN);
        raw.c_iflag &= ~static_cast<tcflag_t>(IXON | ICRNL);
        raw.c_cc[VMIN] = 1;
        raw.c_cc[VTIME] = 0;
        // TCSAFLUSH：切り替える前に打たれていたキーは捨てる．
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) {
            throw std::runtime_error("cannot switch the terminal to key-by-key input");
        }
        write(kEnterScreen);
    }

    ~PosixTerminal() override {
        write(kLeaveScreen);
        tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
    }

    PosixTerminal(const PosixTerminal&) = delete;
    PosixTerminal& operator=(const PosixTerminal&) = delete;

    Key read_key() override {
        for (;;) {
            const int byte = read_byte();
            if (byte < 0 || byte == 0x03 || byte == 0x04) {  // 入力の終わり，Ctrl+C，Ctrl+D
                return Key::of(Key::Kind::Eof);
            }
            if (byte == '\r' || byte == '\n') {
                return Key::of(Key::Kind::Enter);
            }
            if (byte == 0x7F || byte == 0x08) {
                return Key::of(Key::Kind::Backspace);
            }
            if (byte == '\t') {
                return Key::of(Key::Kind::Tab);
            }
            if (byte == 0x1B) {
                // 矢印キーなどは ESC で始まる並びで届く．続きがすぐ来なければ Esc キーそのもの．
                if (!has_input(50)) {
                    return Key::of(Key::Kind::Escape);
                }
                const Key key = read_escape_sequence();
                if (key.kind != Key::Kind::Eof) {
                    return key;
                }
                continue;  // 知らない並びは読み捨てる
            }
            if (byte < 0x20) {
                continue;
            }
            // UTF-8 の 1 文字ぶんを読む．
            std::string text(1, static_cast<char>(byte));
            const int extra = (byte >= 0xF0) ? 3 : (byte >= 0xE0) ? 2 : (byte >= 0xC0) ? 1 : 0;
            for (int i = 0; i < extra; ++i) {
                const int next = read_byte();
                if (next < 0) {
                    return Key::of(Key::Kind::Eof);
                }
                text += static_cast<char>(next);
            }
            return Key::character(std::move(text));
        }
    }

    void write(std::string_view text) override {
        while (!text.empty()) {
            const ssize_t n = ::write(STDOUT_FILENO, text.data(), text.size());
            if (n < 0 && errno == EINTR) {
                continue;  // シグナルで中断されただけ
            }
            if (n <= 0) {
                return;
            }
            text.remove_prefix(static_cast<std::size_t>(n));
        }
    }

    void discard_input() override { tcflush(STDIN_FILENO, TCIFLUSH); }

private:
    // 1 バイト読む．入力が終わったら -1．
    static int read_byte() {
        for (;;) {
            unsigned char byte = 0;
            const ssize_t n = ::read(STDIN_FILENO, &byte, 1);
            if (n == 1) {
                return byte;
            }
            if (n < 0 && errno == EINTR) {
                continue;  // シグナルで中断されただけ
            }
            return -1;
        }
    }

    // timeout_ms ミリ秒のあいだに入力が届くか．
    static bool has_input(int timeout_ms) {
        for (;;) {
            pollfd fd{STDIN_FILENO, POLLIN, 0};
            const int ready = poll(&fd, 1, timeout_ms);
            if (ready < 0 && errno == EINTR) {
                continue;
            }
            return ready > 0;
        }
    }

    // ESC の後ろを読む．知らない並びは Eof（読み捨ての印）を返す．
    static Key read_escape_sequence() {
        const int introducer = read_byte();
        if (introducer != '[' && introducer != 'O') {
            return Key::of(Key::Kind::Eof);
        }
        // CSI：数字と `;` が続き，0x40〜0x7E の 1 文字で終わる．SS3（ESC O）は 1 文字．
        // 並びが途中で止まったら（続きがすぐ来なければ），そこまでを読み捨てる．待ち続けると固まる．
        const auto next_byte = [] { return has_input(50) ? read_byte() : -1; };
        std::string parameters;
        int final_byte = next_byte();
        while (final_byte >= 0 && (final_byte < 0x40 || final_byte > 0x7E) && parameters.size() < 16) {
            parameters += static_cast<char>(final_byte);
            final_byte = next_byte();
        }
        switch (final_byte) {
            case 'A':
                return Key::of(Key::Kind::Up);
            case 'B':
                return Key::of(Key::Kind::Down);
            case 'C':
                return Key::of(Key::Kind::Right);
            case 'D':
                return Key::of(Key::Kind::Left);
            case 'H':
                return Key::of(Key::Kind::Home);
            case 'F':
                return Key::of(Key::Kind::End);
            case '~':
                if (parameters == "3") {
                    return Key::of(Key::Kind::Delete);
                }
                if (parameters == "1" || parameters == "7") {
                    return Key::of(Key::Kind::Home);
                }
                if (parameters == "4" || parameters == "8") {
                    return Key::of(Key::Kind::End);
                }
                break;
            default:
                break;
        }
        return Key::of(Key::Kind::Eof);
    }

    termios saved_{};
};

#endif

}  // namespace

bool stdio_is_interactive() {
#if defined(_WIN32)
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) != 0 &&
           GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode) != 0;
#else
    return isatty(STDIN_FILENO) != 0 && isatty(STDOUT_FILENO) != 0;
#endif
}

std::unique_ptr<Terminal> open_terminal() {
#if defined(_WIN32)
    return std::make_unique<WindowsTerminal>();
#else
    return std::make_unique<PosixTerminal>();
#endif
}

}  // namespace w2b::tui
