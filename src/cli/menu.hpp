// SPDX-License-Identifier: GPL-3.0-or-later
// CUI メニュー：画面で項目を選んで，info / encode / render / distill を実行する．
// フォームの内容から引数の列を作り，コマンドラインと同じ parse_args と run_* に渡す．
#pragma once

#include <string>
#include <vector>

#include "cli/args.hpp"
#include "tui/list_view.hpp"
#include "tui/terminal.hpp"

namespace w2b {

enum class MenuAction { Distill, Encode, Render, Info };

// 機能ごとのフォームの項目．input は入力ファイルの欄に最初から入れておく値（空でもよい）．
// 最後の 2 つは必ず「実行」（id は run）と「戻る」（id は back）のボタン．
std::vector<tui::Item> menu_form_items(MenuAction action, const std::string& input);

// フォームの内容を，コマンドラインの引数の列にする（先頭はサブコマンド名）．
// 既定値のままの項目と，空欄の項目は出さない．
std::vector<std::string> menu_form_args(MenuAction action, const tui::ListView& form);

// 入力ファイルから決める，出力ファイルの既定の名前．入力が空なら空．
//   distill：song.mp3 → song.distill.beat.txt      encode：song.mp3 → song.beat.txt
//   render ：song.beat.txt → song.render.wav
std::string menu_default_output(MenuAction action, const std::string& input);

// 画面に出す「同じことをするコマンド」．空白や `"` を含む引数は `"` で囲む（中の `"` は `\"`）．
// シェルごとの細かい違い（`$` や `%` の展開など）までは面倒を見ない．
std::string menu_command_line(const std::vector<std::string>& args);

// フォームの内容に問題があれば，その説明（1 行）を返す．無ければ空．
std::string menu_form_problem(MenuAction action, const tui::ListView& form);

// メニューを動かす．終了を選ぶか，入力が終わるまで戻らない．戻り値は終了コード（常に 0）．
int run_menu(tui::Terminal& terminal, const MenuOptions& options);

}  // namespace w2b
