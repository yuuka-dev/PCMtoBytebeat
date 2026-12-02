// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cstddef>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "audio/decode.hpp"
#include "cli/args.hpp"
#include "cli/menu.hpp"
#include "distill_fixtures.hpp"
#include "fixtures.hpp"
#include "tui/key.hpp"
#include "tui/list_view.hpp"
#include "tui/terminal.hpp"

using w2b::Command;
using w2b::MenuAction;
using w2b::MenuOptions;
using w2b::parse_args;
using w2b::tui::Key;
using w2b::tui::ListView;

namespace {

using K = Key::Kind;

// 偽の端末：決めておいたキーを順に返し，書かれた内容を覚えておく．キーが尽きたら入力の終わり．
class FakeTerminal : public w2b::tui::Terminal {
public:
    Key read_key() override {
        if (keys_.empty()) {
            return Key::of(K::Eof);
        }
        const Key key = keys_.front();
        keys_.pop_front();
        return key;
    }

    void write(std::string_view text) override { written_ += text; }

    // 偽の端末では，先に積んだキーを残す（数だけ覚えておく）．
    void discard_input() override { ++discards_; }
    int discards() const { return discards_; }

    void press(K kind, int times = 1) {
        for (int i = 0; i < times; ++i) {
            keys_.push_back(Key::of(kind));
        }
    }

    // 文字列を 1 文字（UTF-8 の 1 コードポイント）ずつ打つ．
    void type(const std::string& utf8) {
        for (std::size_t i = 0; i < utf8.size();) {
            const auto lead = static_cast<unsigned char>(utf8[i]);
            const std::size_t length = (lead >= 0xF0) ? 4 : (lead >= 0xE0) ? 3 : (lead >= 0xC0) ? 2 : 1;
            keys_.push_back(Key::character(utf8.substr(i, length)));
            i += length;
        }
    }

    bool all_keys_used() const { return keys_.empty(); }
    const std::string& written() const { return written_; }

    // これまでに描かれた画面のどれかに needle が出たか．
    bool showed(const std::string& needle) const { return written_.find(needle) != std::string::npos; }

private:
    std::deque<Key> keys_;
    std::string written_;
    int discards_ = 0;
};

std::string utf8_of(const std::filesystem::path& path) {
    return w2b::to_utf8(path);
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

ListView form_of(MenuAction action, const std::string& input) {
    return ListView("form", w2b::menu_form_items(action, input));
}

using Args = std::vector<std::string>;

// テスト用の短い曲（8 秒）の WAV．
std::filesystem::path make_song_wav(const fx::TempDir& dir) {
    const auto path = dir.path() / "song.wav";
    fx::write_wav_pcm16(path, fx::to_pcm16(dfx::render_clean(dfx::fixture_song(1000))), 8000, 1);
    return path;
}

}  // namespace

TEST_CASE("N1: 引数なし，menu，ファイル 1 つはメニューを開く") {
    {
        const Command cmd = parse_args(Args{});
        REQUIRE(std::holds_alternative<MenuOptions>(cmd));
        CHECK_FALSE(std::get<MenuOptions>(cmd).input.has_value());
        CHECK(std::get<MenuOptions>(cmd).implicit);
    }
    {
        const Command cmd = parse_args(Args{"menu"});
        REQUIRE(std::holds_alternative<MenuOptions>(cmd));
        CHECK_FALSE(std::get<MenuOptions>(cmd).input.has_value());
        CHECK_FALSE(std::get<MenuOptions>(cmd).implicit);
    }
    {
        const Command cmd = parse_args(Args{"menu", "C:\\music\\a b.mp3"});
        REQUIRE(std::holds_alternative<MenuOptions>(cmd));
        CHECK(std::get<MenuOptions>(cmd).input == std::optional<std::string>("C:\\music\\a b.mp3"));
        CHECK_FALSE(std::get<MenuOptions>(cmd).implicit);
    }
    {
        // exe にファイルをドロップしたときの形．
        const Command cmd = parse_args(Args{"song.mp3"});
        REQUIRE(std::holds_alternative<MenuOptions>(cmd));
        CHECK(std::get<MenuOptions>(cmd).input == std::optional<std::string>("song.mp3"));
        CHECK(std::get<MenuOptions>(cmd).implicit);
    }
    // オプションだけ，知らないサブコマンド + 引数，menu にファイル 2 つは，従来どおり引数エラー．
    CHECK_THROWS_AS(parse_args(Args{"--bogus"}), w2b::UsageError);
    CHECK_THROWS_AS(parse_args(Args{"frobnicate", "a.wav"}), w2b::UsageError);
    CHECK_THROWS_AS(parse_args(Args{"menu", "a.wav", "b.wav"}), w2b::UsageError);
    // 既存のサブコマンドはそのまま．
    CHECK(std::holds_alternative<w2b::HelpOptions>(parse_args(Args{"--help"})));
    CHECK(std::holds_alternative<w2b::InfoOptions>(parse_args(Args{"info", "a.wav"})));
    CHECK(w2b::usage_text().find("menu") != std::string::npos);
}

TEST_CASE("N2: フォーム → 引数の列（distill）") {
    ListView form = form_of(MenuAction::Distill, "song.mp3");
    // 既定値のままなら，入力と出力だけ．
    CHECK(w2b::menu_form_args(MenuAction::Distill, form) == Args{"distill", "song.mp3", "-o", "song.distill.beat.txt"});
    CHECK(w2b::menu_form_problem(MenuAction::Distill, form) == "");

    form.set_value("bpm", "178");
    form.set_value("detect_loop", "yes");
    form.set_value("tolerance", "2");
    form.set_value("loop", "yes");
    form.set_value("dialect", "c");
    form.set_value("rate", "11025");
    form.set_value("start", "1.5");
    form.set_value("duration", "30");
    const Args args = w2b::menu_form_args(MenuAction::Distill, form);
    CHECK(args == Args{"distill", "song.mp3", "-o", "song.distill.beat.txt", "--bpm", "178", "--detect-loop",
                       "--tolerance", "2", "--loop", "--dialect", "c", "--rate", "11025", "--start", "1.5",
                       "--duration", "30"});
    // できた引数は，コマンドラインと同じパーサでそのまま読める．
    const Command cmd = parse_args(args);
    REQUIRE(std::holds_alternative<w2b::DistillOptions>(cmd));
    const auto& o = std::get<w2b::DistillOptions>(cmd);
    CHECK(o.bpm == std::optional<double>(178.0));
    CHECK(o.detect_loop);
    CHECK(o.tolerance == 2);
    CHECK(o.rate == 11025);

    // スタイルは，既定（chiptune）以外を選んだときだけ引数に出る．
    ListView melody = form_of(MenuAction::Distill, "song.mp3");
    melody.set_value("style", "melody");
    const Args melody_args = w2b::menu_form_args(MenuAction::Distill, melody);
    CHECK(melody_args == Args{"distill", "song.mp3", "-o", "song.distill.beat.txt", "--style", "melody"});
    const Command melody_cmd = parse_args(melody_args);
    REQUIRE(std::holds_alternative<w2b::DistillOptions>(melody_cmd));
    CHECK(std::get<w2b::DistillOptions>(melody_cmd).style == w2b::distill::Style::Melody);
    melody.set_value("style", "rhythm");
    const Command rhythm_cmd = parse_args(w2b::menu_form_args(MenuAction::Distill, melody));
    REQUIRE(std::holds_alternative<w2b::DistillOptions>(rhythm_cmd));
    CHECK(std::get<w2b::DistillOptions>(rhythm_cmd).style == w2b::distill::Style::Rhythm);
}

TEST_CASE("N2: フォーム → 引数の列（encode，render，info）") {
    ListView encode = form_of(MenuAction::Encode, "\"C:\\my music\\a.wav\"");
    CHECK(w2b::menu_form_args(MenuAction::Encode, encode) ==
          Args{"encode", "C:\\my music\\a.wav", "-o", "C:\\my music\\a.beat.txt"});
    encode.set_value("bits", "8");
    encode.set_value("normalize", "yes");
    encode.set_value("dither", "tpdf");
    encode.set_value("rate", "");  // 空欄は既定値と同じ扱い
    const Args encode_args = w2b::menu_form_args(MenuAction::Encode, encode);
    CHECK(encode_args == Args{"encode", "C:\\my music\\a.wav", "-o", "C:\\my music\\a.beat.txt", "--bits", "8",
                              "--normalize", "--dither", "tpdf"});
    CHECK(std::holds_alternative<w2b::EncodeOptions>(parse_args(encode_args)));
    CHECK(w2b::menu_command_line(encode_args) ==
          "wav2beat encode \"C:\\my music\\a.wav\" -o \"C:\\my music\\a.beat.txt\" --bits 8 --normalize --dither tpdf");

    ListView render = form_of(MenuAction::Render, "out/a.beat.txt");
    CHECK(w2b::menu_form_args(MenuAction::Render, render) == Args{"render", "out/a.beat.txt", "-o", "out/a.render.wav"});
    render.set_value("duration", "10");
    render.set_value("ref", "a.mp3");
    render.set_value("ref_start", "2");
    const Args render_args = w2b::menu_form_args(MenuAction::Render, render);
    CHECK(render_args == Args{"render", "out/a.beat.txt", "-o", "out/a.render.wav", "--duration", "10", "--ref",
                              "a.mp3", "--ref-start", "2"});
    CHECK(std::holds_alternative<w2b::RenderOptions>(parse_args(render_args)));

    ListView info = form_of(MenuAction::Info, "a.flac");
    CHECK(w2b::menu_form_args(MenuAction::Info, info) == Args{"info", "a.flac"});
    CHECK(w2b::menu_form_problem(MenuAction::Info, info) == "");
}

TEST_CASE("N2: フォームの問題は 1 行で返す") {
    ListView form = form_of(MenuAction::Distill, "");
    CHECK(w2b::menu_form_problem(MenuAction::Distill, form) == "入力ファイルを入れてください");
    form.set_value("input", "a.wav");
    CHECK(w2b::menu_form_problem(MenuAction::Distill, form) == "出力ファイルを入れてください");
    form.set_value("output", "a.txt");
    CHECK(w2b::menu_form_problem(MenuAction::Distill, form) == "");
    // 値の誤りは，コマンドラインと同じメッセージ．
    form.set_value("bpm", "fast");
    CHECK(w2b::menu_form_problem(MenuAction::Distill, form).find("invalid --bpm 'fast'") != std::string::npos);
    form.set_value("bpm", "");
    form.set_value("rate", "100");
    CHECK(w2b::menu_form_problem(MenuAction::Distill, form).find("--rate") != std::string::npos);

    ListView render = form_of(MenuAction::Render, "a.txt");
    render.set_value("ref_start", "3");  // --ref が無い
    CHECK(w2b::menu_form_problem(MenuAction::Render, render).find("--ref-start needs --ref") != std::string::npos);
}

TEST_CASE("N2: `-` で始まるファイル名はオプションと取り違えない．出力の `-`（標準出力）はメニューでは使えない") {
    ListView form = form_of(MenuAction::Encode, "-song.wav");
    form.set_value("output", "-out.txt");
    // `./` を前に付けて渡す（付けないと，パーサが知らないオプションとして弾く）．
    const Args args = w2b::menu_form_args(MenuAction::Encode, form);
    CHECK(args == Args{"encode", "./-song.wav", "-o", "./-out.txt"});
    CHECK(w2b::menu_form_problem(MenuAction::Encode, form) == "");
    const Command cmd = parse_args(args);
    REQUIRE(std::holds_alternative<w2b::EncodeOptions>(cmd));
    CHECK_FALSE(std::get<w2b::EncodeOptions>(cmd).to_stdout);

    ListView render = form_of(MenuAction::Render, "a.txt");
    render.set_value("ref", "-ref.wav");
    CHECK(w2b::menu_form_args(MenuAction::Render, render) ==
          Args{"render", "a.txt", "-o", "a.render.wav", "--ref", "./-ref.wav"});

    // 出力に `-` だけを入れると，コマンドラインでは標準出力の意味になる．メニューでは式が画面に流れるだけなので弾く．
    form.set_value("output", "-");
    CHECK(w2b::menu_form_problem(MenuAction::Encode, form).find("ファイル名") != std::string::npos);
    ListView distill = form_of(MenuAction::Distill, "a.wav");
    distill.set_value("output", " - ");
    CHECK_FALSE(w2b::menu_form_problem(MenuAction::Distill, distill).empty());
}

TEST_CASE("N2: 同じことをするコマンドの表示：空白や引用符を含む引数は囲む") {
    CHECK(w2b::menu_command_line(Args{"info", "a.wav"}) == "wav2beat info a.wav");
    CHECK(w2b::menu_command_line(Args{"info", "my song.wav"}) == "wav2beat info \"my song.wav\"");
    CHECK(w2b::menu_command_line(Args{"info", ""}) == "wav2beat info \"\"");
    CHECK(w2b::menu_command_line(Args{"info", "a\tb.wav"}) == "wav2beat info \"a\tb.wav\"");
    // 引用符は `\"` にする．
    CHECK(w2b::menu_command_line(Args{"info", "say \"hi\".wav"}) == "wav2beat info \"say \\\"hi\\\".wav\"");
    CHECK(w2b::menu_command_line(Args{"info", "a\"b.wav"}) == "wav2beat info \"a\\\"b.wav\"");
}

TEST_CASE("N3: 出力ファイルの既定の名前") {
    CHECK(w2b::menu_default_output(MenuAction::Distill, "song.mp3") == "song.distill.beat.txt");
    CHECK(w2b::menu_default_output(MenuAction::Encode, "song.mp3") == "song.beat.txt");
    CHECK(w2b::menu_default_output(MenuAction::Render, "song.beat.txt") == "song.render.wav");
    CHECK(w2b::menu_default_output(MenuAction::Render, "song.distill.beat.txt") == "song.distill.render.wav");
    CHECK(w2b::menu_default_output(MenuAction::Render, "expr.txt") == "expr.render.wav");
    CHECK(w2b::menu_default_output(MenuAction::Info, "song.mp3") == "");
    CHECK(w2b::menu_default_output(MenuAction::Encode, "") == "");
    // フォルダ名の `.` は拡張子ではない．拡張子の無い名前，日本語，引用符．
    CHECK(w2b::menu_default_output(MenuAction::Encode, "C:\\my.music\\song") == "C:\\my.music\\song.beat.txt");
    CHECK(w2b::menu_default_output(MenuAction::Encode, "/home/a/.hidden") == "/home/a/.hidden.beat.txt");
    CHECK(w2b::menu_default_output(MenuAction::Distill, "\"C:\\音楽\\曲 1.flac\"") == "C:\\音楽\\曲 1.distill.beat.txt");
}

TEST_CASE("N4: 通し：distill を選び，入力を打って実行すると，式のファイルができる") {
    const fx::TempDir dir;
    const auto wav = make_song_wav(dir);
    const auto expected_output = dir.path() / "song.distill.beat.txt";

    FakeTerminal terminal;
    terminal.press(K::Enter);       // メインメニュー：先頭の「短い式にする」
    terminal.type(utf8_of(wav));    // 入力ファイルの欄でそのまま打ち始める
    terminal.press(K::Down);        // 確定して次へ（出力ファイルは自動で入る）
    terminal.press(K::End);         // 末尾（戻る）
    terminal.press(K::Up);          // 実行
    terminal.press(K::Enter);       // 実行する
    terminal.press(K::Enter);       // 結果の画面：戻る
    terminal.press(K::Escape);      // フォーム：戻る
    terminal.press(K::End);         // メインメニュー：終了
    terminal.press(K::Enter);

    const int code = w2b::run_menu(terminal, MenuOptions{});

    CHECK(code == 0);
    CHECK(terminal.all_keys_used());
    CHECK(std::filesystem::exists(expected_output));
    CHECK(read_file(expected_output).size() > 500);
    // 画面に出たもの：メインメニュー，フォーム，同じことをするコマンド，実行中，結果．
    CHECK(terminal.showed("短い式にする（distill"));
    CHECK(terminal.showed("出力ファイル（式）"));
    CHECK(terminal.showed("コマンド: wav2beat distill "));
    CHECK(terminal.showed(utf8_of(expected_output)));
    CHECK(terminal.showed("実行中"));
    CHECK(terminal.showed("結果：成功"));
    CHECK(terminal.showed("verify: ok"));
    CHECK(terminal.showed("chroma match: "));
    // 実行の後に，待っている間のキー入力を 1 回捨てている．
    CHECK(terminal.discards() == 1);
}

TEST_CASE("N5: 入力が終わったら，どの画面からでも抜ける") {
    const fx::TempDir dir;
    const auto wav = make_song_wav(dir);
    // メインメニュー，フォーム，文字の編集中，結果の画面のそれぞれでキーが尽きる．
    for (int stop_at = 0; stop_at < 4; ++stop_at) {
        CAPTURE(stop_at);
        FakeTerminal terminal;
        if (stop_at >= 1) {
            terminal.press(K::Down, 3);  // 情報を見る
            terminal.press(K::Enter);
        }
        if (stop_at == 2) {
            terminal.press(K::Enter);    // 入力ファイルの編集を始めたところで終わる
        }
        if (stop_at == 3) {
            terminal.press(K::Down);
            terminal.press(K::Enter);    // 実行して，結果の画面で終わる
        }
        MenuOptions options;
        options.input = utf8_of(wav);
        CHECK(w2b::run_menu(terminal, options) == 0);
        CHECK(terminal.all_keys_used());
    }
}

TEST_CASE("N5: 通し：info．ファイルを渡して開くと，入力が埋まっている") {
    const fx::TempDir dir;
    const auto wav = make_song_wav(dir);

    FakeTerminal terminal;
    terminal.press(K::Down, 3);  // 情報を見る
    terminal.press(K::Enter);
    terminal.press(K::Down);     // 入力は埋まっているので，実行へ
    terminal.press(K::Enter);
    terminal.press(K::Enter);    // 結果：戻る
    // ここでキーが尽きる（入力の終わり）→ メニューを抜ける．

    MenuOptions options;
    options.input = utf8_of(wav);
    const int code = w2b::run_menu(terminal, options);

    CHECK(code == 0);
    CHECK(terminal.showed("結果：成功"));
    CHECK(terminal.showed("sample rate: 8000 Hz"));
    CHECK(terminal.showed("channels: 1"));
}

TEST_CASE("N5: 通し：入力が無いまま実行しても何も実行せず，問題を表示する．失敗は結果の画面に出る") {
    const fx::TempDir dir;

    FakeTerminal terminal;
    terminal.press(K::Down);     // 忠実な式にする
    terminal.press(K::Enter);
    terminal.press(K::End);
    terminal.press(K::Up);       // 実行
    terminal.press(K::Enter);    // 入力が無いので実行されない
    terminal.press(K::Home);     // 入力ファイルへ
    terminal.press(K::Enter);    // 編集を始める
    terminal.type(utf8_of(dir.path() / "missing.wav"));
    terminal.press(K::Enter);    // 確定
    terminal.press(K::End);
    terminal.press(K::Up);
    terminal.press(K::Enter);    // 実行 → ファイルが無いので失敗
    terminal.press(K::Enter);    // 結果：戻る
    terminal.press(K::End);
    terminal.press(K::Enter);    // フォーム：戻る
    terminal.press(K::Escape);   // メインメニュー：Esc で終了

    const int code = w2b::run_menu(terminal, MenuOptions{});

    CHECK(code == 0);
    CHECK(terminal.all_keys_used());
    CHECK(terminal.showed("未入力・誤り: 入力ファイルを入れてください"));
    CHECK(terminal.showed("結果：失敗（終了コード 1）"));
    CHECK(terminal.showed("error: "));
    CHECK_FALSE(std::filesystem::exists(dir.path() / "missing.beat.txt"));
}

TEST_CASE("N5: 式のファイルを渡すと「書き戻す」が最初に選ばれている．既にある出力には注意を出す") {
    const fx::TempDir dir;
    const auto expr = dir.path() / "tone.beat.txt";
    {
        std::ofstream f(expr, std::ios::binary);
        f << "t<800?t*8%256:128";
    }
    const auto wav = dir.path() / "tone.render.wav";

    FakeTerminal terminal;
    terminal.press(K::Enter);  // 最初から「式を WAV に書き戻す」にカーソルがある
    terminal.press(K::End);
    terminal.press(K::Up);
    terminal.press(K::Enter);  // 実行
    terminal.press(K::Enter);  // 結果：戻る（フォームに戻ると，出力ファイルが既にある）
    terminal.press(K::Down);   // 画面を描き直させる

    MenuOptions options;
    options.input = utf8_of(expr);
    const int code = w2b::run_menu(terminal, options);

    CHECK(code == 0);
    CHECK(std::filesystem::exists(wav));
    CHECK(std::filesystem::file_size(wav) == 44 + 800);
    CHECK(terminal.showed("結果：成功"));
    CHECK(terminal.showed("注意: 出力ファイルは既にあります"));
}
