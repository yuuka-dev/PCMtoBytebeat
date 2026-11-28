// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "audio/decode.hpp"
#include "audio/quantize.hpp"
#include "audio/resample.hpp"
#include "beat/emit.hpp"
#include "cli/args.hpp"
#include "cli/commands.hpp"
#include "encode/table.hpp"
#include "fixtures.hpp"

using w2b::Command;
using w2b::Dialect;
using w2b::Dither;
using w2b::EncodeOptions;
using w2b::HelpOptions;
using w2b::InfoOptions;
using w2b::parse_args;
using w2b::run_encode;
using w2b::run_info;
using w2b::UsageError;

namespace {

Command parse(std::vector<std::string> args) {
    return parse_args(args);
}

// UsageError のメッセージを返す．投げなければ空文字列．
std::string usage_error_of(std::vector<std::string> args) {
    try {
        parse_args(args);
    } catch (const UsageError& e) {
        return e.what();
    }
    return "";
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

std::size_t line_count(const std::string& text) {
    return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n'));
}

// 1 kHz サイン（44100 Hz，1 秒，16bit モノラル）の WAV を作る．
std::filesystem::path make_sine_wav(const fx::TempDir& dir) {
    const auto path = dir.path() / "sine.wav";
    fx::write_wav_pcm16(path, fx::to_pcm16(fx::sine(1000.0, 0.5, 44100, 44100)), 44100, 1);
    return path;
}

// run_encode と同じ手順を直接つないで，期待する式を作る．
std::string expected_expression(const std::filesystem::path& input, std::uint32_t rate, int bits, Dialect dialect,
                                bool loop) {
    const auto audio = w2b::decode_file(input);
    const auto codes = w2b::quantize(w2b::resample(audio.mono, audio.sample_rate, rate), bits, Dither::None);
    return w2b::emit(w2b::build_table_program(codes, bits, loop), dialect);
}

struct Result {
    int code;
    std::string out;
    std::string err;
};

Result encode(const EncodeOptions& options) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = run_encode(options, out, err);
    return {code, out.str(), err.str()};
}

}  // namespace

TEST_CASE("C1: 引数の既定値と各オプション") {
    SUBCASE("既定値") {
        const Command cmd = parse({"encode", "in.wav", "-o", "out.txt"});
        REQUIRE(std::holds_alternative<EncodeOptions>(cmd));
        const auto& o = std::get<EncodeOptions>(cmd);
        CHECK(o.input == std::filesystem::path("in.wav"));
        CHECK(o.output == std::filesystem::path("out.txt"));
        CHECK_FALSE(o.to_stdout);
        CHECK(o.rate == 8000);
        CHECK(o.bits == 6);
        CHECK(o.dialect == Dialect::Js);
        CHECK(o.dither == Dither::None);
        CHECK(o.start == 0.0);
        CHECK_FALSE(o.duration.has_value());
        CHECK_FALSE(o.loop);
        CHECK_FALSE(o.normalize);
    }
    SUBCASE("全オプション（入力はオプションの後ろでもよい）") {
        const Command cmd = parse({"encode", "-o", "-", "--mode", "table", "--rate", "11025", "--bits", "8",
                                   "--dialect", "c", "--start", "1.5", "--duration", "2", "--loop", "--dither",
                                   "tpdf", "--normalize", "in.flac"});
        REQUIRE(std::holds_alternative<EncodeOptions>(cmd));
        const auto& o = std::get<EncodeOptions>(cmd);
        CHECK(o.input == std::filesystem::path("in.flac"));
        CHECK(o.to_stdout);
        CHECK(o.rate == 11025);
        CHECK(o.bits == 8);
        CHECK(o.dialect == Dialect::C);
        CHECK(o.dither == Dither::Tpdf);
        CHECK(o.start == 1.5);
        CHECK(o.duration == std::optional<double>(2.0));
        CHECK(o.loop);
        CHECK(o.normalize);
    }
    SUBCASE("info と help") {
        const Command info = parse({"info", "a.mp3"});
        REQUIRE(std::holds_alternative<InfoOptions>(info));
        CHECK(std::get<InfoOptions>(info).input == std::filesystem::path("a.mp3"));
        CHECK(std::holds_alternative<HelpOptions>(parse({"--help"})));
        CHECK(std::holds_alternative<HelpOptions>(parse({"-h"})));
        CHECK(contains(w2b::usage_text(), "wav2beat encode"));
    }
}

TEST_CASE("C2: 不正な引数は 1 行の UsageError になる") {
    const std::vector<std::vector<std::string>> cases = {
        {},
        {"frobnicate"},
        {"info"},
        {"info", "a.wav", "b.wav"},
        {"encode", "in.wav"},
        {"encode", "-o", "out.txt"},
        {"encode", "in.wav", "extra.wav", "-o", "out.txt"},
        {"encode", "in.wav", "-o", "out.txt", "--bits", "7"},
        {"encode", "in.wav", "-o", "out.txt", "--bits", "six"},
        {"encode", "in.wav", "-o", "out.txt", "--dialect", "py"},
        {"encode", "in.wav", "-o", "out.txt", "--rate", "0"},
        {"encode", "in.wav", "-o", "out.txt", "--rate", "abc"},
        {"encode", "in.wav", "-o", "out.txt", "--rate", "8000x"},
        {"encode", "in.wav", "-o", "out.txt", "--rate", "200000"},
        {"encode", "in.wav", "-o", "out.txt", "--mode", "foo"},
        {"encode", "in.wav", "-o", "out.txt", "--wat"},
        {"encode", "in.wav", "-o", "out.txt", "--rate"},
        {"encode", "in.wav", "-o", "out.txt", "--start", "-1"},
        {"encode", "in.wav", "-o", "out.txt", "--start", "nan"},
        {"encode", "in.wav", "-o", "out.txt", "--duration", "0"},
        {"encode", "in.wav", "-o", "out.txt", "--dither", "x"},
    };
    for (const auto& args : cases) {
        std::string joined;
        for (const auto& a : args) {
            joined += a + " ";
        }
        CAPTURE(joined);
        const std::string message = usage_error_of(args);
        CHECK_FALSE(message.empty());
        CHECK(line_count(message) == 0);
    }

    SUBCASE("先のフェーズのモードは「未実装」と伝える") {
        CHECK(contains(usage_error_of({"encode", "in.wav", "-o", "o.txt", "--mode", "notes"}), "not implemented"));
        CHECK(contains(usage_error_of({"encode", "in.wav", "-o", "o.txt", "--mode", "evolve"}), "not implemented"));
    }
}

TEST_CASE("C3: encode は式だけをファイルに書き，情報は stderr に出す") {
    fx::TempDir dir;
    EncodeOptions o;
    o.input = make_sine_wav(dir);
    o.output = dir.path() / "out.beat.txt";

    const Result r = encode(o);

    REQUIRE(r.code == 0);
    const std::string expr = read_file(o.output);
    CHECK(expr == expected_expression(o.input, 8000, 6, Dialect::Js, false));
    CHECK(expr.back() != '\n');
    CHECK(r.out.empty());
    CHECK(contains(r.err, "mode: table"));
    CHECK(contains(r.err, "dialect: js"));
    CHECK(contains(r.err, "bits: 6"));
    CHECK(contains(r.err, "sample rate: 8000 Hz"));
    CHECK(contains(r.err, "samples: 8000"));
    CHECK(contains(r.err, "duration: 1.000 s"));
    CHECK(contains(r.err, "expression: " + std::to_string(expr.size()) + " bytes"));
    CHECK(contains(r.err, "verify: ok"));
    CHECK(contains(r.err, "2^31"));
    CHECK_FALSE(contains(r.err, "warning"));
    CHECK_FALSE(contains(r.err, "player's sample rate"));
}

TEST_CASE("C4: -o - は式を stdout に出し，stderr には式を混ぜない") {
    fx::TempDir dir;
    EncodeOptions o;
    o.input = make_sine_wav(dir);
    o.to_stdout = true;

    const Result r = encode(o);

    REQUIRE(r.code == 0);
    CHECK(r.out == expected_expression(o.input, 8000, 6, Dialect::Js, false));
    CHECK_FALSE(contains(r.err, "charCodeAt"));
    CHECK(contains(r.err, "expression: " + std::to_string(r.out.size()) + " bytes"));
}

TEST_CASE("C5: --start / --duration で切り出す") {
    fx::TempDir dir;
    EncodeOptions o;
    o.input = make_sine_wav(dir);
    o.to_stdout = true;

    SUBCASE("0.25 秒から 0.5 秒ぶん") {
        o.start = 0.25;
        o.duration = 0.5;
        const Result r = encode(o);
        REQUIRE(r.code == 0);
        CHECK(contains(r.err, "samples: 4000"));
        CHECK(contains(r.err, "duration: 0.500 s"));
    }
    SUBCASE("--duration が残りより長ければ最後まで") {
        o.start = 0.5;
        o.duration = 10.0;
        const Result r = encode(o);
        REQUIRE(r.code == 0);
        CHECK(contains(r.err, "samples: 4000"));
    }
    SUBCASE("--start が曲の長さを超えたら 1 行のエラー") {
        o.start = 5.0;
        const Result r = encode(o);
        CHECK(r.code == 1);
        CHECK(r.out.empty());
        CHECK(r.err.rfind("error:", 0) == 0);
        CHECK(line_count(r.err) == 1);
    }
}

TEST_CASE("C6: 式が 1 MiB を超えたら警告する") {
    fx::TempDir dir;
    const auto path = dir.path() / "long.wav";
    // 8000 Hz で 140 秒 → 6bit で約 1.14 MB
    fx::write_wav_pcm16(path, fx::to_pcm16(fx::sine(440.0, 0.5, 8000, 8000 * 140)), 8000, 1);
    EncodeOptions o;
    o.input = path;
    o.output = dir.path() / "long.beat.txt";

    const Result r = encode(o);

    REQUIRE(r.code == 0);
    CHECK(read_file(o.output).size() > w2b::kLargeExpressionBytes);
    CHECK(contains(r.err, "warning"));
    CHECK(contains(r.err, "1 MiB"));
}

TEST_CASE("C7: info は形式・レート・チャンネル数・長さを stdout に出す") {
    fx::TempDir dir;
    const auto path = dir.path() / "stereo.wav";
    fx::write_wav_f32(path, fx::constant(0.1f, 2000), 48000, 2);

    SUBCASE("読めるファイル") {
        std::ostringstream out;
        std::ostringstream err;
        const int code = run_info(InfoOptions{path}, out, err);
        CHECK(code == 0);
        CHECK(contains(out.str(), "format: wav"));
        CHECK(contains(out.str(), "sample rate: 48000 Hz"));
        CHECK(contains(out.str(), "channels: 2"));
        CHECK(contains(out.str(), "frames: 1000"));
        CHECK(contains(out.str(), "duration: 0.021 s"));
        CHECK(err.str().empty());
    }
    SUBCASE("stdout に書けなければ成功扱いにしない") {
        std::ostringstream out;
        out.setstate(std::ios::badbit);
        std::ostringstream err;
        const int code = run_info(InfoOptions{path}, out, err);
        CHECK(code == 1);
        CHECK(err.str().rfind("error:", 0) == 0);
        CHECK(line_count(err.str()) == 1);
    }
    SUBCASE("読めないファイルは 1 行のエラー") {
        std::ostringstream out;
        std::ostringstream err;
        const int code = run_info(InfoOptions{dir.path() / "missing.wav"}, out, err);
        CHECK(code == 1);
        CHECK(out.str().empty());
        CHECK(err.str().rfind("error:", 0) == 0);
        CHECK(line_count(err.str()) == 1);
    }
}

TEST_CASE("C8: 出力先に書けなければ 1 行のエラー") {
    fx::TempDir dir;
    EncodeOptions o;
    o.input = make_sine_wav(dir);
    o.output = dir.path() / "no_such_dir" / "out.beat.txt";

    const Result r = encode(o);

    CHECK(r.code == 1);
    CHECK(r.err.rfind("error:", 0) == 0);
    CHECK(contains(r.err, "out.beat.txt"));
    CHECK(line_count(r.err) == 1);
}

TEST_CASE("C8b: stdout に書けなければ成功扱いにしない") {
    fx::TempDir dir;
    EncodeOptions o;
    o.input = make_sine_wav(dir);
    o.to_stdout = true;
    std::ostringstream out;
    out.setstate(std::ios::badbit);  // 閉じたパイプや満杯のディスクに相当
    std::ostringstream err;

    const int code = run_encode(o, out, err);

    CHECK(code == 1);
    CHECK(err.str().rfind("error:", 0) == 0);
    CHECK(line_count(err.str()) == 1);
}

TEST_CASE("C9: 8000 Hz 以外ではプレイヤー側の設定を促す") {
    fx::TempDir dir;
    EncodeOptions o;
    o.input = make_sine_wav(dir);
    o.to_stdout = true;
    o.rate = 11025;

    const Result r = encode(o);

    REQUIRE(r.code == 0);
    CHECK(contains(r.err, "sample rate: 11025 Hz"));
    CHECK(contains(r.err, "samples: 11025"));
    CHECK(contains(r.err, "set the player's sample rate to 11025 Hz"));
}

TEST_CASE("C11: --normalize は小さい音を量子化の全段に広げる") {
    fx::TempDir dir;
    const auto path = dir.path() / "quiet.wav";
    // 振幅 0.25 の 1 kHz サイン（8000 Hz なのでリサンプルなし）．16bit で 0.25 はちょうど 8192 / 32768．
    fx::write_wav_pcm16(path, fx::to_pcm16(fx::sine(1000.0, 0.25, 8000, 8000)), 8000, 1);
    EncodeOptions o;
    o.input = path;
    o.to_stdout = true;

    SUBCASE("指定なし：最大のコードは 40（'K'）までしか使わない") {
        const Result r = encode(o);
        REQUIRE(r.code == 0);
        CHECK_FALSE(contains(r.out, "b"));
        CHECK(contains(r.out, "K"));
        CHECK_FALSE(contains(r.err, "normalize"));
    }
    SUBCASE("指定あり：両端のコード（63 = 'b'，1 = '$'）まで使い，倍率を表示する") {
        o.normalize = true;
        const Result r = encode(o);
        REQUIRE(r.code == 0);
        CHECK(contains(r.out, "b"));
        CHECK(contains(r.out, "$"));
        CHECK(contains(r.err, "normalize: on, gain: +12.0 dB"));
        CHECK(contains(r.err, "verify: ok"));
    }
}

TEST_CASE("C10: c 方言・8bit・ループ・ディザの指定が式と表示に反映される") {
    fx::TempDir dir;
    EncodeOptions o;
    o.input = make_sine_wav(dir);
    o.to_stdout = true;
    o.bits = 8;
    o.dialect = Dialect::C;
    o.loop = true;

    SUBCASE("ディザなし") {
        const Result r = encode(o);
        REQUIRE(r.code == 0);
        CHECK(r.out == expected_expression(o.input, 8000, 8, Dialect::C, true));
        CHECK(contains(r.err, "dialect: c"));
        CHECK(contains(r.err, "bits: 8"));
        CHECK(contains(r.err, "loop: on"));
        CHECK(contains(r.err, "dither: none"));
    }
    SUBCASE("TPDF ディザ") {
        o.dither = Dither::Tpdf;
        const Result r = encode(o);
        REQUIRE(r.code == 0);
        CHECK(r.out != expected_expression(o.input, 8000, 8, Dialect::C, true));
        CHECK(contains(r.err, "dither: tpdf"));
        CHECK(contains(r.err, "verify: ok"));
    }
}
