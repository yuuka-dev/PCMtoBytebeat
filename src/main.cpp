// SPDX-License-Identifier: GPL-3.0-or-later
// wav2beat：音声ファイルを Bytebeat の式に変換する CLI．
// ここは引数の受け取りとサブコマンドへの分岐だけを行う．
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <system_error>
#include <variant>
#include <vector>

#include "audio/decode.hpp"
#include "cli/args.hpp"
#include "cli/commands.hpp"
#include "cli/menu.hpp"
#include "tui/terminal.hpp"

namespace {

// CUI メニューを開く．対話できない場合（パイプ，CI など）は開かずに，引数エラーにする．
int open_menu(const w2b::MenuOptions& options) {
    if (options.implicit && options.input) {
        // サブコマンドでない引数 1 つはファイルとみなしている．無ければ，打ち間違えたサブコマンドとして扱う．
        std::error_code ignored;
        const std::u8string u8(options.input->begin(), options.input->end());
        if (!std::filesystem::exists(std::filesystem::path(u8), ignored)) {
            throw w2b::UsageError("unknown command '" + *options.input + "' (and there is no such file)");
        }
    }
    if (!w2b::tui::stdio_is_interactive()) {
        throw w2b::UsageError(options.implicit && !options.input ? "no command given"
                                                                 : "the menu needs an interactive terminal");
    }
    const std::unique_ptr<w2b::tui::Terminal> terminal = w2b::tui::open_terminal();
    return w2b::run_menu(*terminal, options);
}

// 終了コード：0 = 成功，1 = 実行時エラー，2 = 引数エラー．
int run(const std::vector<std::string>& args) {
    try {
        const w2b::Command command = w2b::parse_args(args);
        if (std::holds_alternative<w2b::HelpOptions>(command)) {
            std::cout << w2b::usage_text();
            std::cout.flush();
            return std::cout ? 0 : 1;
        }
        if (const auto* info = std::get_if<w2b::InfoOptions>(&command)) {
            return w2b::run_info(*info, std::cout, std::cerr);
        }
        if (const auto* encode = std::get_if<w2b::EncodeOptions>(&command)) {
            return w2b::run_encode(*encode, std::cout, std::cerr);
        }
        if (const auto* render = std::get_if<w2b::RenderOptions>(&command)) {
            return w2b::run_render(*render, std::cout, std::cerr);
        }
        if (const auto* distill = std::get_if<w2b::DistillOptions>(&command)) {
            return w2b::run_distill(*distill, std::cout, std::cerr);
        }
        return open_menu(std::get<w2b::MenuOptions>(command));
    } catch (const w2b::UsageError& e) {
        std::cerr << "error: " << e.what() << " (run 'wav2beat --help' for usage)\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}

}  // namespace

#if defined(_WIN32)
// Windows では引数を UTF-16 で受け取り，UTF-8 にして渡す（日本語のファイル名を通すため）．
int wmain(int argc, wchar_t** argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        args.push_back(w2b::to_utf8(std::filesystem::path(argv[i])));
    }
    return run(args);
}
#else
int main(int argc, char** argv) {
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(argv[i]);
    }
    return run(args);
}
#endif
