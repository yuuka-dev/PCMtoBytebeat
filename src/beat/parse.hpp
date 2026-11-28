// SPDX-License-Identifier: GPL-3.0-or-later
// 式テキスト → IR．
//
// 受け付けるのは emit が出す文法の範囲だけ（js / c 方言のどちらも読める）：
//   program := { 名前 '=' 文字列 ',' } expr
//   二項演算：* %  >  + -  >  << >>  >  <（左結合），三項演算 ?:
//   整数除算は (a/b|0) の形だけ．素の `/` と `|` は受け付けない（JS では浮動小数の計算になるため）
//   テーブル参照："…".charCodeAt(i) または "…"[i]（先頭で代入した名前でもよい）
#pragma once

#include <stdexcept>
#include <string_view>

#include "beat/ir.hpp"

namespace w2b {

// 式の木の深さの上限（評価器が再帰なので，スタックを使い切らないようにする）．
inline constexpr int kMaxExpressionDepth = 1000;
// 括弧・?:・添字の入れ子の上限（パーサが再帰なので，同じ理由）．
inline constexpr int kMaxExpressionNesting = 100;

// 式テキストの誤り．what() は 1 行："parse error at offset 123: expected ')'"（offset は先頭からのバイト数）．
class ParseError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// 式テキストを IR にする．先頭の UTF-8 BOM と，前後・トークン間の空白と改行は読み飛ばす．
// 同じ中身の文字列リテラルは 1 つのテーブルにまとめる．誤りがあれば ParseError．
ir::Program parse_expression(std::string_view text);

}  // namespace w2b
