// SPDX-License-Identifier: GPL-3.0-or-later
// スタイル：解析の結果（共通）から，どの音をどんなシンセで鳴らすかを決めて式にする部分の差し替え口．
//
//   音声 → analyze（共通）→ arrange（スタイルごと）→ IR → emit
//
// スタイルを足すときは，「解析 → 自分の楽譜の型」「楽譜 → IR」「参照シンセ」を 1 つのモジュールに書き，
// ここの arrange に 1 つ分岐を足す．CLI・照合・クロマ一致率は Arrangement だけを見るので，変えなくてよい．
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "beat/ir.hpp"
#include "distill/analysis.hpp"

namespace w2b::distill {

enum class Style {
    Chiptune,  // 3 声 + ノイズ（矩形波 2・三角波 1・ノイズ）．パターン辞書で鳴らす
    Melody,    // 旋律だけの 1 行式（のこぎり波）
    Rhythm,    // 打楽器（キック・スネア・ハット）とベース．パターン辞書で鳴らす
};

// 表示・オプション用の名前（"chiptune" / "melody" / "rhythm"）．
const char* style_name(Style style);

// 名前からスタイルを引く．知らない名前なら nullopt．
std::optional<Style> style_from_name(std::string_view name);

// スタイルが作ったもの．
struct Arrangement {
    ir::Program program;
    std::uint32_t tick = 0;   // 1 ステップのサンプル数
    std::size_t steps = 0;    // ステップ数（式の長さは tick × steps サンプル）
    // 参照シンセ：式が鳴らすはずの音を C++ で素直に書いたもの（時刻 t → 出力バイト）．
    // ループするかどうかは作るときに決まっている．
    std::function<std::uint8_t(std::uint64_t)> reference;
    std::vector<std::string> report;   // スタイルごとの報告の行（改行なし）
    double tuning_error_cents = 0.0;   // 平均律からのずれの最大値
};

// 解析の結果を，スタイル style の式にする．
//   tolerance：パターンをまとめるときの許容誤差（0〜8．パターン辞書を使わないスタイルでは無視する）．
//   loop     ：式を最後まで行ったら先頭に戻す．
// 解析にステップが無い，tolerance が範囲外などは std::invalid_argument．
Arrangement arrange(Style style, const Analysis& analysis, int tolerance, bool loop);

// 検証：IR を t = 0..(全サンプル数 + 1 ステップ) で評価した出力バイトが，参照シンセと一致するか調べる．
// 最初に食い違った t を返す．すべて一致なら nullopt．
std::optional<std::uint64_t> first_mismatch(const Arrangement& arrangement);

// 参照シンセの出力 count サンプルを (バイト - 128) / 128 の float にしたもの．
std::vector<float> render_reference(const Arrangement& arrangement, std::uint64_t count);

}  // namespace w2b::distill
