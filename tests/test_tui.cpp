// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

#include "tui/key.hpp"
#include "tui/list_view.hpp"
#include "tui/text.hpp"

using namespace w2b::tui;

namespace {

using K = Key::Kind;

ListView sample_view() {
    return ListView("題名", {Item::text("input", "入力ファイル", "", "（未指定）"),
                             Item::choice("bits", "ビット数", {"6", "8"}, "6"),
                             Item::toggle("loop", "ループ"),
                             Item::button("run", "[ 実行 ]")});
}

void type(ListView& view, const std::string& ascii) {
    for (const char c : ascii) {
        view.handle(Key::character(std::string(1, c)));
    }
}

bool any_line_contains(const ListView& view, const std::string& needle) {
    const auto lines = view.lines();
    return std::any_of(lines.begin(), lines.end(),
                       [&](const Line& line) { return line.text.find(needle) != std::string::npos; });
}

std::string selected_line(const ListView& view) {
    for (const Line& line : view.lines()) {
        if (line.selected) {
            return line.text;
        }
    }
    return "";
}

}  // namespace

TEST_CASE("U1: 表示幅は ASCII が 1，全角が 2") {
    CHECK(display_width("") == 0);
    CHECK(display_width("abc") == 3);
    CHECK(display_width("入力") == 4);
    CHECK(display_width("入力 file.wav") == 13);
    CHECK(display_width("（自動）") == 8);
    CHECK(display_width("ｱ") == 1);     // 半角カナは 1
    CHECK(display_width("é") == 1);
    CHECK(display_width("\xE3\x81") == 2);  // 途中で切れた UTF-8 は 1 バイト 1 桁
    CHECK(display_width("\x81\x82") == 2);  // 先頭バイトの無い続きのバイト
    CHECK(display_width("a\xE3" "b") == 3);  // 続きのバイトが来ない先頭バイト
    CHECK(display_width("\xFF") == 1);
    CHECK(pad_right("入力", 8) == "入力    ");
    CHECK(pad_right("abcdef", 3) == "abcdef");
}

TEST_CASE("U1: 末尾の 1 文字を取り除く") {
    std::string s = "ab";
    pop_last_character(s);
    CHECK(s == "a");
    pop_last_character(s);
    CHECK(s.empty());
    pop_last_character(s);
    CHECK(s.empty());

    std::string jp = "C:\\音楽\\曲";
    pop_last_character(jp);
    CHECK(jp == "C:\\音楽\\");
    std::string emoji = "a\xF0\x9F\x8E\xB5";  // a + 4 バイトの文字
    pop_last_character(emoji);
    CHECK(emoji == "a");
    // 壊れた UTF-8 でも範囲の外には出ない（続きのバイトだけの並び）．
    std::string broken = "\x81\x82\x83\x84\x85";
    pop_last_character(broken);
    CHECK(broken.size() == 1);  // 1 回に取り除くのは最大 4 バイト
    pop_last_character(broken);
    pop_last_character(broken);
    CHECK(broken.empty());
}

TEST_CASE("U1: パスの前後の空白と引用符を取り除く") {
    CHECK(trim_path("  a.wav ") == "a.wav");
    CHECK(trim_path("\"C:\\my music\\a.wav\"") == "C:\\my music\\a.wav");
    CHECK(trim_path(" \"a b.wav\"\r\n") == "a b.wav");
    CHECK(trim_path("\"") == "\"");
    CHECK(trim_path("") == "");
    CHECK(trim_path("a\"b") == "a\"b");
}

TEST_CASE("U2: 上下の移動は端で折り返す") {
    ListView view = sample_view();
    CHECK(view.cursor() == 0);
    CHECK(view.handle(Key::of(K::Down)) == Event::None);
    CHECK(view.cursor() == 1);
    view.handle(Key::of(K::Up));
    view.handle(Key::of(K::Up));
    CHECK(view.cursor() == 3);  // 先頭から上は末尾へ
    view.handle(Key::of(K::Down));
    CHECK(view.cursor() == 0);  // 末尾から下は先頭へ
    view.handle(Key::of(K::End));
    CHECK(view.cursor() == 3);
    view.handle(Key::of(K::Home));
    CHECK(view.cursor() == 0);
}

TEST_CASE("U2: 選択肢と，はい・いいえの切り替え") {
    ListView view = sample_view();
    view.set_cursor(1);
    CHECK(view.handle(Key::of(K::Enter)) == Event::Changed);
    CHECK(view.value("bits") == "8");
    CHECK(view.handle(Key::of(K::Right)) == Event::Changed);
    CHECK(view.value("bits") == "6");  // 末尾の次は先頭
    CHECK(view.handle(Key::of(K::Left)) == Event::Changed);
    CHECK(view.value("bits") == "8");
    CHECK(view.handle(Key::character(" ")) == Event::Changed);
    CHECK(view.value("bits") == "6");

    view.set_cursor(2);
    CHECK_FALSE(view.is_on("loop"));
    CHECK(view.handle(Key::of(K::Enter)) == Event::Changed);
    CHECK(view.is_on("loop"));
    CHECK(view.handle(Key::of(K::Left)) == Event::Changed);
    CHECK_FALSE(view.is_on("loop"));
    CHECK(view.handle(Key::character(" ")) == Event::Changed);
    CHECK(view.is_on("loop"));
}

TEST_CASE("U2: ボタンは Enter で押される．Esc は戻る，入力の終わりは終了") {
    ListView view = sample_view();
    view.set_cursor(3);
    CHECK(view.handle(Key::of(K::Enter)) == Event::Pressed);
    CHECK(view.current().id == "run");
    CHECK(view.handle(Key::of(K::Left)) == Event::None);
    CHECK(view.handle(Key::of(K::Escape)) == Event::Back);
    CHECK(view.handle(Key::of(K::Eof)) == Event::Quit);
}

TEST_CASE("U3: 文字の編集：Enter で始めて，Enter で確定する") {
    ListView view = sample_view();
    CHECK(view.handle(Key::of(K::Enter)) == Event::None);
    CHECK(view.editing());
    type(view, "a.wav");
    CHECK(view.value("input") == "");  // 確定するまで値は変わらない
    CHECK(view.handle(Key::of(K::Enter)) == Event::Changed);
    CHECK_FALSE(view.editing());
    CHECK(view.value("input") == "a.wav");

    // もう一度編集すると，今の値の続きから打てる．Backspace は 1 文字ずつ消す．
    view.handle(Key::of(K::Enter));
    view.handle(Key::of(K::Backspace));
    view.handle(Key::of(K::Backspace));
    view.handle(Key::of(K::Backspace));
    type(view, "mp3");
    view.handle(Key::of(K::Enter));
    CHECK(view.value("input") == "a.mp3");
}

TEST_CASE("U3: 編集の取り消し，日本語，引用符，全消去") {
    ListView view = sample_view();
    view.set_value("input", "old.wav");

    // Esc は編集をやめて元の値に戻す（画面からは抜けない）．
    view.handle(Key::of(K::Enter));
    type(view, "xyz");
    CHECK(view.handle(Key::of(K::Escape)) == Event::None);
    CHECK_FALSE(view.editing());
    CHECK(view.value("input") == "old.wav");

    // Delete で全部消してから，日本語を含むパスを貼り付ける（引用符つき）．
    view.handle(Key::of(K::Enter));
    view.handle(Key::of(K::Delete));
    type(view, "\"C:\\");
    view.handle(Key::character("音"));
    view.handle(Key::character("楽"));
    view.handle(Key::character("x"));
    view.handle(Key::of(K::Backspace));
    type(view, " a.wav\"");
    CHECK(view.handle(Key::of(K::Enter)) == Event::Changed);
    CHECK(view.value("input") == "C:\\音楽 a.wav");
}

TEST_CASE("U3: 文字の項目の上でそのまま打ち始めると，内容を置き換える") {
    ListView view = sample_view();
    view.set_value("input", "old.wav");

    CHECK(view.handle(Key::character("n")) == Event::None);
    CHECK(view.editing());
    type(view, "ew.wav");
    // 編集中に上下キーを押すと，確定してから移動する．
    CHECK(view.handle(Key::of(K::Down)) == Event::Changed);
    CHECK(view.value("input") == "new.wav");
    CHECK(view.cursor() == 1);
    CHECK_FALSE(view.editing());

    // 文字の項目でないところで打った文字は無視する．
    CHECK(view.handle(Key::character("z")) == Event::None);
    CHECK(view.value("bits") == "6");

    // 編集中に入力が終わったら終了．
    view.set_cursor(0);
    view.handle(Key::of(K::Enter));
    CHECK(view.handle(Key::of(K::Eof)) == Event::Quit);
}

TEST_CASE("U4: 描画：題名，項目と値，選んでいる行，フッター") {
    ListView view = sample_view();
    view.set_footer({"コマンド: wav2beat info", "↑↓: 選ぶ"});

    const auto lines = view.lines();
    REQUIRE(lines.size() >= 8);
    CHECK(lines[0].text == "題名");
    CHECK(lines[1].text.empty());
    // ラベルは表示幅をそろえる（いちばん長い「入力ファイル」は 12 桁）．
    CHECK(lines[2].text == "> 入力ファイル : （未指定）");
    CHECK(lines[2].selected);
    CHECK(lines[3].text == "  ビット数     : 6");
    CHECK_FALSE(lines[3].selected);
    CHECK(lines[4].text == "  ループ       : いいえ");
    CHECK(lines[5].text == "  [ 実行 ]");
    CHECK(lines[6].text.empty());
    CHECK(lines[7].text == "コマンド: wav2beat info");
    CHECK(lines[8].text == "↑↓: 選ぶ");

    view.set_value("input", "a.wav");
    view.handle(Key::of(K::Down));
    view.handle(Key::of(K::Down));
    view.handle(Key::of(K::Enter));
    CHECK(any_line_contains(view, "  入力ファイル : a.wav"));
    CHECK(selected_line(view) == "> ループ       : はい");

    // 編集中は，打っている文字列の末尾にカーソルの印を出す．
    view.set_cursor(0);
    view.handle(Key::of(K::Enter));
    view.handle(Key::character("b"));
    CHECK(selected_line(view) == "> 入力ファイル : a.wavb_");
}

TEST_CASE("U4: 端末に書く文字列：画面を消して描き直し，選んでいる行を反転表示にする") {
    const std::string screen = to_screen({Line{"title", false}, Line{"> item", true}, Line{"", false}});
    CHECK(screen.rfind("\x1b[H\x1b[J", 0) == 0);
    CHECK(screen.find("title\r\n") != std::string::npos);
    CHECK(screen.find("\x1b[7m> item\x1b[0m\r\n") != std::string::npos);
}

TEST_CASE("U4: 画面に出す文字列の制御文字は「?」に置き換える（ファイル名などに紛れた端末の制御列を実行させない）") {
    CHECK(printable("abc 日本語") == "abc 日本語");
    CHECK(printable("a\x1b[2Jb") == "a?[2Jb");          // ESC
    CHECK(printable("a\rb\nc\td") == "a?b?c?d");        // CR，LF，タブ
    CHECK(printable(std::string("a\0b", 3)) == "a?b");   // NUL
    CHECK(printable("a\x7f" "b") == "a?b");              // DEL
    CHECK(printable("a\xC2\x9B" "2Jb") == "a?2Jb");      // C1 の CSI（U+009B）
    CHECK(printable("\xC2\xA9") == "\xC2\xA9");          // U+00A9（©）はそのまま

    // to_screen が出すエスケープは，自分で付けたものだけ．
    const std::string screen = to_screen({Line{"name\x1b[2J.wav", true}});
    CHECK(screen == "\x1b[H\x1b[J\x1b[7mname?[2J.wav\x1b[0m\r\n");
}

TEST_CASE("U5: 無い id，空の一覧は例外") {
    ListView view = sample_view();
    CHECK_THROWS_AS(view.value("nope"), std::out_of_range);
    CHECK_THROWS_AS(view.set_value("nope", "x"), std::out_of_range);
    CHECK_THROWS_AS(view.set_cursor(4), std::out_of_range);
    CHECK_THROWS_AS(ListView("t", {}), std::invalid_argument);
}
