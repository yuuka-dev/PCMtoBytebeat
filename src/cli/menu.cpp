// SPDX-License-Identifier: GPL-3.0-or-later
#include "cli/menu.hpp"

#include <cstring>
#include <filesystem>
#include <sstream>
#include <system_error>
#include <utility>
#include <variant>

#include "cli/commands.hpp"
#include "tui/text.hpp"

namespace w2b {

namespace {

using tui::Item;
using tui::ListView;

const char* subcommand(MenuAction action) {
    switch (action) {
        case MenuAction::Distill:
            return "distill";
        case MenuAction::Encode:
            return "encode";
        case MenuAction::Render:
            return "render";
        case MenuAction::Info:
            return "info";
    }
    return "";
}

const char* form_title(MenuAction action) {
    switch (action) {
        case MenuAction::Distill:
            return "短い式にする（distill．採譜して，近似の式を作る）";
        case MenuAction::Encode:
            return "忠実な式にする（encode．波形をそのまま詰める．長い）";
        case MenuAction::Render:
            return "式を WAV に書き戻す（render）";
        case MenuAction::Info:
            return "音声ファイルの情報を見る（info）";
    }
    return "";
}

std::filesystem::path path_from_utf8(const std::string& s) {
    std::u8string u8(s.size(), u8'\0');
    std::memcpy(u8.data(), s.data(), s.size());
    return std::filesystem::path(u8);
}

bool file_exists(const std::string& utf8) {
    std::error_code ignored;
    return !utf8.empty() && std::filesystem::exists(path_from_utf8(utf8), ignored);
}

bool ends_with(const std::string& text, const std::string& suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// ファイル名を引数にする．`-` で始まる名前は，オプションと取り違えられないよう `./` を前に付ける．
std::string file_argument(const std::string& text) {
    const std::string value = tui::trim_path(text);
    return (!value.empty() && value.front() == '-') ? "./" + value : value;
}

// 文字列を行に分ける（末尾の空行は落とす）．
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::string line;
    std::istringstream stream(text);
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        lines.push_back(line);
    }
    while (!lines.empty() && lines.back().empty()) {
        lines.pop_back();
    }
    return lines;
}

void draw(tui::Terminal& terminal, const ListView& view) {
    terminal.write(tui::to_screen(view.lines()));
}

struct RunResult {
    int code = 0;
    std::string text;  // stderr と stdout に出た内容
};

RunResult execute(const Command& command) {
    std::ostringstream out;
    std::ostringstream err;
    RunResult result;
    if (const auto* info = std::get_if<InfoOptions>(&command)) {
        result.code = run_info(*info, out, err);
    } else if (const auto* encode = std::get_if<EncodeOptions>(&command)) {
        result.code = run_encode(*encode, out, err);
    } else if (const auto* render = std::get_if<RenderOptions>(&command)) {
        result.code = run_render(*render, out, err);
    } else if (const auto* distill = std::get_if<DistillOptions>(&command)) {
        result.code = run_distill(*distill, out, err);
    }
    result.text = err.str() + out.str();
    return result;
}

// フォームのフッター：同じことをするコマンド，問題や注意，キーの説明．
void update_footer(MenuAction action, ListView& form) {
    std::vector<std::string> footer;
    footer.push_back("コマンド: " + menu_command_line(menu_form_args(action, form)));
    const std::string problem = menu_form_problem(action, form);
    if (!problem.empty()) {
        footer.push_back("未入力・誤り: " + problem);
    } else if (action != MenuAction::Info && file_exists(form.value("output"))) {
        footer.push_back("注意: 出力ファイルは既にあります（実行すると上書きします）");
    }
    footer.push_back("");
    footer.push_back(form.editing() ? "Enter: 確定  Esc: 取り消し  Backspace: 1 文字消す  Delete: 全部消す"
                                    : "↑↓: 選ぶ  Enter: 編集・切り替え・実行  ←→: 切り替え  Esc: 戻る");
    form.set_footer(std::move(footer));
}

enum class Leave { Back, Quit };

// 結果の画面．Enter か Esc で戻る．
Leave show_result(tui::Terminal& terminal, const std::string& command_line, const RunResult& result) {
    ListView view(result.code == 0 ? "結果：成功" : "結果：失敗（終了コード " + std::to_string(result.code) + "）",
                  {Item::button("back", "[ 戻る ]")});
    std::vector<std::string> body = {"コマンド: " + command_line, ""};
    for (std::string& line : split_lines(result.text)) {
        body.push_back(std::move(line));
    }
    view.set_body(std::move(body));
    view.set_footer({"Enter: 戻る"});
    for (;;) {
        draw(terminal, view);
        const tui::Event event = view.handle(terminal.read_key());
        if (event == tui::Event::Quit) {
            return Leave::Quit;
        }
        if (event == tui::Event::Pressed || event == tui::Event::Back) {
            return Leave::Back;
        }
    }
}

// 機能 1 つぶんのフォーム．input は入力ファイルの欄の値で，抜けるときに書き戻す（ほかの機能に引き継ぐ）．
Leave run_form(tui::Terminal& terminal, MenuAction action, std::string& input) {
    ListView form(form_title(action), menu_form_items(action, input));
    std::string auto_output = (action == MenuAction::Info) ? std::string() : form.value("output");

    for (;;) {
        update_footer(action, form);
        draw(terminal, form);
        const tui::Event event = form.handle(terminal.read_key());
        input = form.value("input");

        if (event == tui::Event::Quit) {
            return Leave::Quit;
        }
        if (event == tui::Event::Back) {
            return Leave::Back;
        }
        if (event == tui::Event::Changed && action != MenuAction::Info) {
            // 出力ファイルが空か，自動で入れた名前のままなら，入力ファイルに合わせて入れ直す．
            const std::string& output = form.value("output");
            if (output.empty() || output == auto_output) {
                auto_output = menu_default_output(action, input);
                form.set_value("output", auto_output);
            }
        }
        if (event != tui::Event::Pressed) {
            continue;
        }
        if (form.current().id == "back") {
            return Leave::Back;
        }

        // 実行．問題があれば，フッターに出したまま何もしない．
        if (!menu_form_problem(action, form).empty()) {
            continue;
        }
        const std::vector<std::string> args = menu_form_args(action, form);
        const std::string command_line = menu_command_line(args);
        ListView waiting("実行中…（終わるまでお待ちください）", {Item::button("wait", "コマンド: " + command_line)});
        draw(terminal, waiting);
        const RunResult result = execute(parse_args(args));
        // 実行中に押されたキーは捨てる（待っている間の Enter で，結果の画面がすぐ閉じてしまわないように）．
        terminal.discard_input();
        if (show_result(terminal, command_line, result) == Leave::Quit) {
            return Leave::Quit;
        }
    }
}

}  // namespace

std::vector<tui::Item> menu_form_items(MenuAction action, const std::string& input) {
    const std::string in = tui::trim_path(input);
    std::vector<Item> items;
    switch (action) {
        case MenuAction::Distill:
            items = {
                Item::text("input", "入力ファイル（WAV / MP3 / FLAC）", in, "（Enter で入力．ファイルをドロップしてもよい）"),
                Item::text("output", "出力ファイル（式）", menu_default_output(action, in), "（未入力）"),
                Item::choice("style", "スタイル（chiptune = 3 声 + ノイズ，melody = 旋律だけ，rhythm = 打楽器とベース）",
                             {"chiptune", "melody", "rhythm"}, "chiptune"),
                Item::text("bpm", "テンポ（BPM）", "", "（自動で推定）"),
                Item::toggle("detect_loop", "繰り返しを探して 1 周分だけにする"),
                Item::choice("tolerance", "似たパターンをまとめる強さ（0 = まとめない）",
                             {"0", "1", "2", "3", "4", "5", "6", "7", "8"}, "0"),
                Item::toggle("loop", "最後まで行ったら先頭に戻る"),
                Item::choice("dialect", "方言", {"js", "c"}, "js"),
                Item::text("rate", "サンプルレート（Hz）", "8000", "8000"),
                Item::text("start", "開始位置（秒）", "", "（先頭から）"),
                Item::text("duration", "長さ（秒）", "", "（最後まで）"),
            };
            break;
        case MenuAction::Encode:
            items = {
                Item::text("input", "入力ファイル（WAV / MP3 / FLAC）", in, "（Enter で入力．ファイルをドロップしてもよい）"),
                Item::text("output", "出力ファイル（式）", menu_default_output(action, in), "（未入力）"),
                Item::choice("bits", "ビット数（8 は音がよく，式が長い）", {"6", "8"}, "6"),
                Item::toggle("normalize", "音量を最大にそろえてから変換する"),
                Item::toggle("loop", "最後まで行ったら先頭に戻る"),
                Item::choice("dither", "ディザ", {"none", "tpdf"}, "none"),
                Item::choice("dialect", "方言", {"js", "c"}, "js"),
                Item::text("rate", "サンプルレート（Hz）", "8000", "8000"),
                Item::text("start", "開始位置（秒）", "", "（先頭から）"),
                Item::text("duration", "長さ（秒）", "", "（最後まで）"),
            };
            break;
        case MenuAction::Render:
            items = {
                Item::text("input", "式のファイル", in, "（Enter で入力．ファイルをドロップしてもよい）"),
                Item::text("output", "出力ファイル（WAV）", menu_default_output(action, in), "（未入力）"),
                Item::text("rate", "サンプルレート（Hz）", "8000", "8000"),
                Item::text("duration", "長さ（秒）", "", "（式から決める．ループする式では必要）"),
                Item::text("ref", "比べる元の音声", "", "（比べない）"),
                Item::text("ref_start", "元の音声の開始位置（秒）", "", "（先頭から）"),
            };
            break;
        case MenuAction::Info:
            items = {
                Item::text("input", "入力ファイル（WAV / MP3 / FLAC）", in, "（Enter で入力．ファイルをドロップしてもよい）"),
            };
            break;
    }
    items.push_back(Item::button("run", "[ 実行 ]"));
    items.push_back(Item::button("back", "[ 戻る ]"));
    return items;
}

std::vector<std::string> menu_form_args(MenuAction action, const tui::ListView& form) {
    std::vector<std::string> args = {subcommand(action)};
    const auto add_file = [&](const char* option, const char* id) {
        const std::string value = file_argument(form.value(id));
        if (!value.empty()) {
            args.emplace_back(option);
            args.push_back(value);
        }
    };
    const auto add_value = [&](const char* option, const char* id) {
        const std::string value = tui::trim_path(form.value(id));
        if (!value.empty()) {
            args.emplace_back(option);
            args.push_back(value);
        }
    };
    const auto add_unless = [&](const char* option, const char* id, const char* default_value) {
        const std::string value = tui::trim_path(form.value(id));
        if (!value.empty() && value != default_value) {
            args.emplace_back(option);
            args.push_back(value);
        }
    };
    const auto add_flag = [&](const char* option, const char* id) {
        if (form.is_on(id)) {
            args.emplace_back(option);
        }
    };

    const std::string input = file_argument(form.value("input"));
    if (!input.empty()) {
        args.push_back(input);
    }
    switch (action) {
        case MenuAction::Distill:
            add_file("-o", "output");
            add_unless("--style", "style", "chiptune");
            add_value("--bpm", "bpm");
            add_flag("--detect-loop", "detect_loop");
            add_unless("--tolerance", "tolerance", "0");
            add_flag("--loop", "loop");
            add_unless("--dialect", "dialect", "js");
            add_unless("--rate", "rate", "8000");
            add_value("--start", "start");
            add_value("--duration", "duration");
            break;
        case MenuAction::Encode:
            add_file("-o", "output");
            add_unless("--bits", "bits", "6");
            add_flag("--normalize", "normalize");
            add_flag("--loop", "loop");
            add_unless("--dither", "dither", "none");
            add_unless("--dialect", "dialect", "js");
            add_unless("--rate", "rate", "8000");
            add_value("--start", "start");
            add_value("--duration", "duration");
            break;
        case MenuAction::Render:
            add_file("-o", "output");
            add_unless("--rate", "rate", "8000");
            add_value("--duration", "duration");
            add_file("--ref", "ref");
            add_value("--ref-start", "ref_start");
            break;
        case MenuAction::Info:
            break;
    }
    return args;
}

std::string menu_default_output(MenuAction action, const std::string& input) {
    std::string base = tui::trim_path(input);
    if (base.empty() || action == MenuAction::Info) {
        return "";
    }
    // 拡張子を外す（render は `.beat.txt` をまとめて外す）．フォルダ名の中の `.` は触らない．
    if (action == MenuAction::Render && ends_with(base, ".beat.txt")) {
        base.erase(base.size() - std::strlen(".beat.txt"));
    } else {
        const std::size_t separator = base.find_last_of("/\\");
        const std::size_t name_start = (separator == std::string::npos) ? 0 : separator + 1;
        const std::size_t dot = base.find_last_of('.');
        if (dot != std::string::npos && dot > name_start) {
            base.erase(dot);
        }
    }
    switch (action) {
        case MenuAction::Distill:
            return base + ".distill.beat.txt";
        case MenuAction::Encode:
            return base + ".beat.txt";
        case MenuAction::Render:
            return base + ".render.wav";
        case MenuAction::Info:
            break;
    }
    return "";
}

std::string menu_command_line(const std::vector<std::string>& args) {
    std::string line = "wav2beat";
    for (const std::string& arg : args) {
        // 空，空白や引用符を含む引数は `"` で囲み，中の `"` は `\"` にする．
        if (!arg.empty() && arg.find_first_of(" \t\r\n\"") == std::string::npos) {
            line += " " + arg;
            continue;
        }
        line += " \"";
        for (const char c : arg) {
            if (c == '"') {
                line += '\\';
            }
            line += c;
        }
        line += '"';
    }
    return line;
}

std::string menu_form_problem(MenuAction action, const tui::ListView& form) {
    if (tui::trim_path(form.value("input")).empty()) {
        return "入力ファイルを入れてください";
    }
    if (action != MenuAction::Info) {
        const std::string output = tui::trim_path(form.value("output"));
        if (output.empty()) {
            return "出力ファイルを入れてください";
        }
        if (output == "-") {
            // コマンドラインでは標準出力の意味．メニューでは式が画面に流れるだけなので受け付けない．
            return "出力に「-」は使えません（ファイル名を入れてください）";
        }
    }
    try {
        parse_args(menu_form_args(action, form));
    } catch (const UsageError& e) {
        return e.what();
    }
    return "";
}

int run_menu(tui::Terminal& terminal, const MenuOptions& options) {
    std::string input = options.input ? tui::trim_path(*options.input) : std::string();

    ListView main_menu("wav2beat - 音声を Bytebeat の式にする",
                       {Item::button("distill", "短い式にする（distill．チップチューン風・旋律だけ・リズム重視の近似）"),
                        Item::button("encode", "忠実な式にする（encode．波形をそのまま詰める．長い）"),
                        Item::button("render", "式を WAV に書き戻す（render）"),
                        Item::button("info", "音声ファイルの情報を見る（info）"),
                        Item::button("quit", "終了")});
    main_menu.set_footer({"↑↓: 選ぶ  Enter: 決定  Esc: 終了"});
    // 式のファイル（.txt）を渡されたら，書き戻しを最初に選んでおく．
    if (ends_with(input, ".txt")) {
        main_menu.set_cursor(2);
    }

    for (;;) {
        draw(terminal, main_menu);
        const tui::Event event = main_menu.handle(terminal.read_key());
        if (event == tui::Event::Quit || event == tui::Event::Back) {
            return 0;
        }
        if (event != tui::Event::Pressed) {
            continue;
        }
        const std::size_t choice = main_menu.cursor();
        if (choice >= 4) {
            return 0;
        }
        const MenuAction actions[] = {MenuAction::Distill, MenuAction::Encode, MenuAction::Render, MenuAction::Info};
        if (run_form(terminal, actions[choice], input) == Leave::Quit) {
            return 0;
        }
    }
}

}  // namespace w2b
