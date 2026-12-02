// SPDX-License-Identifier: GPL-3.0-or-later
// コマンドライン引数の解析．
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <variant>

#include "audio/quantize.hpp"
#include "beat/emit.hpp"
#include "distill/style.hpp"

namespace w2b {

struct HelpOptions {};

struct InfoOptions {
    std::filesystem::path input;
};

struct EncodeOptions {
    std::filesystem::path input;
    std::filesystem::path output;    // to_stdout が true のときは使わない
    bool to_stdout = false;          // `-o -`
    std::uint32_t rate = 8000;       // 出力サンプルレート（Hz）
    int bits = 6;                    // 6 か 8
    Dialect dialect = Dialect::Js;
    Dither dither = Dither::None;
    double start = 0.0;              // 切り出し開始（秒）
    std::optional<double> duration;  // 切り出す長さ（秒）．未指定なら最後まで
    bool loop = false;
    bool normalize = false;          // 量子化の前にピークを 1.0 に合わせる
};

struct RenderOptions {
    std::filesystem::path input;               // 式ファイル
    std::filesystem::path output;              // 書き出す WAV
    std::uint32_t rate = 8000;                 // 式を鳴らすサンプルレート（Hz）．encode --rate と同じ値
    std::optional<double> duration;            // 書き出す長さ（秒）．未指定なら式か参照から決める
    std::optional<std::filesystem::path> ref;  // SNR を測る元音源
    double ref_start = 0.0;                    // 元音源の切り出し開始（秒）．encode --start と同じ値
};

struct DistillOptions {
    std::filesystem::path input;
    std::filesystem::path output;    // to_stdout が true のときは使わない
    bool to_stdout = false;          // `-o -`
    std::uint32_t rate = 8000;       // 出力サンプルレート（Hz）．4000〜48000
    Dialect dialect = Dialect::Js;
    double start = 0.0;              // 切り出し開始（秒）
    std::optional<double> duration;  // 切り出す長さ（秒）．未指定なら最後まで
    std::optional<double> bpm;       // テンポ．未指定なら推定する
    bool loop = false;               // 式を最後まで行ったら先頭に戻す
    bool detect_loop = false;        // 楽譜の繰り返しを探し，見つかったら 1 周分だけを式にする
    int tolerance = 0;               // パターンをまとめるときの許容誤差（0〜8）
    distill::Style style = distill::Style::Chiptune;  // どんな式にするか
};

// CUI メニューを開く．
struct MenuOptions {
    std::optional<std::string> input;  // 入力ファイルの欄に最初から入れておくパス（UTF-8）
    bool implicit = false;             // `menu` と書かずに開いた（引数なし，またはファイル 1 つだけ）
};

using Command =
    std::variant<HelpOptions, InfoOptions, EncodeOptions, RenderOptions, DistillOptions, MenuOptions>;

// 引数の誤り．メッセージは 1 行．
class UsageError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// args は argv[0] を除いた引数（UTF-8）．誤りがあれば UsageError．
//   引数なし，`menu [file]`，サブコマンドでない引数 1 つ（ファイルとみなす）は MenuOptions になる．
Command parse_args(std::span<const std::string> args);

// 使い方の説明（複数行）．
std::string usage_text();

}  // namespace w2b
