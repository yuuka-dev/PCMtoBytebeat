// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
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
using w2b::RenderOptions;
using w2b::run_encode;
using w2b::run_info;
using w2b::run_render;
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

Result render(const RenderOptions& options) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = run_render(options, out, err);
    return {code, out.str(), err.str()};
}

void write_text(const std::filesystem::path& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary);
    f << text;
}

// 997 Hz・振幅 0.9 のサイン（1 秒，16bit モノラル）の WAV を作る．
// 997 Hz は 8000 Hz と割り切れないので，量子化誤差が周期的にならない．
std::filesystem::path make_test_tone(const fx::TempDir& dir, std::uint32_t rate) {
    const auto path = dir.path() / "tone.wav";
    fx::write_wav_pcm16(path, fx::to_pcm16(fx::sine(997.0, 0.9, rate, rate)), rate, 1);
    return path;
}

// WAV のデータ部（44 バイトのヘッダの後ろ）．
std::vector<std::uint8_t> wav_data(const std::filesystem::path& path) {
    const std::string bytes = read_file(path);
    if (bytes.size() < 44) {
        return {};
    }
    return std::vector<std::uint8_t>(bytes.begin() + 44, bytes.end());
}

// stderr の `snr: 36.7 dB` から数値を取る．行が無ければ -1000．
double snr_of(const std::string& err) {
    const std::size_t at = err.find("snr: ");
    return (at == std::string::npos) ? -1000.0 : std::stod(err.substr(at + 5));
}

// 終了コード 1 で，stderr が 1 行の `error:` になっているか．
bool is_one_line_error(const Result& r) {
    return r.code == 1 && r.err.rfind("error:", 0) == 0 && line_count(r.err) == 1;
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
    // 引数なしと，サブコマンドでない引数 1 つは，メニューを開く指定になった（test_menu の N1）．
    const std::vector<std::vector<std::string>> cases = {
        {"--frobnicate"},
        {"frobnicate", "a.wav"},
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

TEST_CASE("RC1: render の引数の既定値と各オプション") {
    SUBCASE("既定値") {
        const Command cmd = parse({"render", "e.txt", "-o", "o.wav"});
        REQUIRE(std::holds_alternative<RenderOptions>(cmd));
        const auto& o = std::get<RenderOptions>(cmd);
        CHECK(o.input == std::filesystem::path("e.txt"));
        CHECK(o.output == std::filesystem::path("o.wav"));
        CHECK(o.rate == 8000);
        CHECK_FALSE(o.duration.has_value());
        CHECK_FALSE(o.ref.has_value());
        CHECK(o.ref_start == 0.0);
    }
    SUBCASE("全オプション") {
        const Command cmd = parse({"render", "--rate", "11025", "--duration", "2.5", "--ref", "src.mp3",
                                   "--ref-start", "1.5", "--output", "o.wav", "e.txt"});
        REQUIRE(std::holds_alternative<RenderOptions>(cmd));
        const auto& o = std::get<RenderOptions>(cmd);
        CHECK(o.input == std::filesystem::path("e.txt"));
        CHECK(o.output == std::filesystem::path("o.wav"));
        CHECK(o.rate == 11025);
        CHECK(o.duration == std::optional<double>(2.5));
        CHECK(o.ref == std::optional<std::filesystem::path>("src.mp3"));
        CHECK(o.ref_start == 1.5);
    }
    CHECK(contains(w2b::usage_text(), "wav2beat render"));
}

TEST_CASE("RC2: render の不正な引数は 1 行の UsageError になる") {
    const std::vector<std::vector<std::string>> cases = {
        {"render"},
        {"render", "e.txt"},
        {"render", "-o", "o.wav"},
        {"render", "e.txt", "f.txt", "-o", "o.wav"},
        {"render", "e.txt", "-o", "-"},
        {"render", "e.txt", "-o", "o.wav", "--rate", "0"},
        {"render", "e.txt", "-o", "o.wav", "--rate", "x"},
        {"render", "e.txt", "-o", "o.wav", "--duration", "0"},
        {"render", "e.txt", "-o", "o.wav", "--duration", "-1"},
        {"render", "e.txt", "-o", "o.wav", "--duration"},
        {"render", "e.txt", "-o", "o.wav", "--ref"},
        {"render", "e.txt", "-o", "o.wav", "--ref-start", "1"},
        {"render", "e.txt", "-o", "o.wav", "--ref", "a.wav", "--ref-start", "-1"},
        {"render", "e.txt", "-o", "o.wav", "--bits", "8"},
        {"render", "e.txt", "-o", "o.wav", "--wat"},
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
}

TEST_CASE("RC3: encode した式を render すると量子化コードの出力バイトに戻る") {
    fx::TempDir dir;
    const auto tone = make_test_tone(dir, 8000);
    const auto audio = w2b::decode_file(tone);

    for (const int bits : {6, 8}) {
        for (const Dialect dialect : {Dialect::Js, Dialect::C}) {
            CAPTURE(bits);
            CAPTURE(w2b::dialect_name(dialect));
            EncodeOptions e;
            e.input = tone;
            e.output = dir.path() / "expr.beat.txt";
            e.bits = bits;
            e.dialect = dialect;
            REQUIRE(encode(e).code == 0);

            RenderOptions o;
            o.input = e.output;
            o.output = dir.path() / "back.wav";
            const Result r = render(o);

            REQUIRE(r.code == 0);
            std::vector<std::uint8_t> expected;
            for (const std::uint8_t code : w2b::quantize(audio.mono, bits, Dither::None)) {
                expected.push_back(w2b::output_byte_of(code, bits));
            }
            REQUIRE(expected.size() == 8000);
            CHECK(wav_data(o.output) == expected);
            CHECK(contains(r.err, "samples: 8000"));
            CHECK_FALSE(contains(r.err, "snr:"));
        }
    }
}

TEST_CASE("RC4: --ref で元音源との SNR を表示する") {
    fx::TempDir dir;
    const auto tone = make_test_tone(dir, 8000);
    EncodeOptions e;
    e.input = tone;
    e.output = dir.path() / "expr.beat.txt";
    RenderOptions o;
    o.input = e.output;
    o.output = dir.path() / "back.wav";
    o.ref = tone;

    SUBCASE("6bit：計算値 36.7 dB") {
        REQUIRE(encode(e).code == 0);
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(snr_of(r.err) == doctest::Approx(36.7).epsilon(0.055));  // ±2 dB
        CHECK(contains(r.err, "compared 8000 samples"));
        CHECK(contains(r.err, "gain "));
        CHECK(contains(r.err, "offset "));
    }
    SUBCASE("8bit：計算値 48.9 dB") {
        e.bits = 8;
        REQUIRE(encode(e).code == 0);
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(snr_of(r.err) == doctest::Approx(48.9).epsilon(0.041));  // ±2 dB
    }
    SUBCASE("--normalize で音量を変えた式でも SNR は下がらない（ゲインを合わせて測る）") {
        e.normalize = true;
        REQUIRE(encode(e).code == 0);
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(snr_of(r.err) > 34.7);
    }
    SUBCASE("無音の参照では n/a と出す") {
        const auto silent = dir.path() / "silent.wav";
        fx::write_wav_pcm16(silent, fx::to_pcm16(fx::constant(0.0f, 8000)), 8000, 1);
        REQUIRE(encode(e).code == 0);
        o.ref = silent;
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(contains(r.err, "snr: n/a"));
    }
    SUBCASE("参照に NaN があればその組だけ飛ばす（「参照が短い」とは言わない）") {
        auto samples = fx::sine(997.0, 0.9, 8000, 8000);
        samples[100] = std::numeric_limits<float>::quiet_NaN();
        const auto with_nan = dir.path() / "nan.wav";
        fx::write_wav_f32(with_nan, samples, 8000, 1);
        REQUIRE(encode(e).code == 0);
        o.ref = with_nan;
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(contains(r.err, "compared 7999 samples"));
        CHECK(snr_of(r.err) > 34.7);
        CHECK_FALSE(contains(r.err, "shorter"));
    }
}

TEST_CASE("RC5: ループする式は長さの指定が要る") {
    fx::TempDir dir;
    const auto tone = make_test_tone(dir, 8000);
    EncodeOptions e;
    e.input = tone;
    e.output = dir.path() / "loop.beat.txt";
    e.loop = true;
    RenderOptions o;
    o.input = e.output;
    o.output = dir.path() / "back.wav";

    SUBCASE("--duration も --ref も無ければエラー") {
        REQUIRE(encode(e).code == 0);
        const Result r = render(o);
        CHECK(is_one_line_error(r));
        CHECK(contains(r.err, "--duration"));
        CHECK_FALSE(std::filesystem::exists(o.output));
    }
    SUBCASE("--duration 2.5 → 20000 サンプル（2 周半）") {
        REQUIRE(encode(e).code == 0);
        o.duration = 2.5;
        const Result r = render(o);
        REQUIRE(r.code == 0);
        const auto data = wav_data(o.output);
        REQUIRE(data.size() == 20000);
        CHECK(data[8000 + 123] == data[123]);
        CHECK(contains(r.err, "samples: 20000"));
        CHECK(contains(r.err, "duration: 2.500 s"));
    }
    SUBCASE("--ref だけなら参照の長さ") {
        REQUIRE(encode(e).code == 0);
        o.ref = tone;
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(wav_data(o.output).size() == 8000);
        CHECK(snr_of(r.err) > 30.0);
    }
    SUBCASE("--duration は式の t<N より優先する") {
        e.loop = false;
        REQUIRE(encode(e).code == 0);
        o.duration = 0.25;
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(wav_data(o.output).size() == 2000);
    }
}

TEST_CASE("RC6: --ref-start は encode --start と同じ位置から参照を切り出す") {
    fx::TempDir dir;
    const auto tone = make_test_tone(dir, 44100);
    EncodeOptions e;
    e.input = tone;
    e.output = dir.path() / "cut.beat.txt";
    e.start = 0.25;
    e.duration = 0.5;
    REQUIRE(encode(e).code == 0);
    RenderOptions o;
    o.input = e.output;
    o.output = dir.path() / "back.wav";
    o.ref = tone;

    SUBCASE("同じ位置なら高い SNR") {
        o.ref_start = 0.25;
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(contains(r.err, "compared 4000 samples"));
        CHECK(snr_of(r.err) > 30.0);
    }
    SUBCASE("位置がずれていれば低い SNR") {
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(snr_of(r.err) < 10.0);
    }
    SUBCASE("--ref-start が参照の長さを超えたら 1 行のエラー") {
        o.ref_start = 5.0;
        const Result r = render(o);
        CHECK(is_one_line_error(r));
        CHECK(contains(r.err, "--ref-start"));
    }
    SUBCASE("参照が式より短ければ，短いほうで比べてその旨を出す") {
        o.ref_start = 0.5;  // 残り 0.5 秒ぶん → 4000 サンプル．式を 1 秒ぶん書き出す
        o.duration = 1.0;
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(wav_data(o.output).size() == 8000);
        CHECK(contains(r.err, "compared 4000 samples"));
        CHECK(contains(r.err, "shorter"));
    }
}

TEST_CASE("RC7: render の失敗は 1 行のエラーで，WAV を作らない") {
    fx::TempDir dir;
    const auto good = dir.path() / "good.txt";
    write_text(good, "t<100?t:128");
    RenderOptions o;
    o.input = good;
    o.output = dir.path() / "out.wav";

    SUBCASE("式の文法エラー（位置つき）") {
        const auto bad = dir.path() / "bad.txt";
        write_text(bad, "t+");
        o.input = bad;
        const Result r = render(o);
        CHECK(is_one_line_error(r));
        CHECK(contains(r.err, "offset 2"));
        CHECK_FALSE(std::filesystem::exists(o.output));
    }
    SUBCASE("式ファイルが無い") {
        o.input = dir.path() / "missing.txt";
        const Result r = render(o);
        CHECK(is_one_line_error(r));
        CHECK(contains(r.err, "missing.txt"));
    }
    SUBCASE("出力先ディレクトリが無い") {
        o.output = dir.path() / "no_such_dir" / "out.wav";
        const Result r = render(o);
        CHECK(is_one_line_error(r));
        CHECK(contains(r.err, "out.wav"));
    }
    SUBCASE("--ref が読めない") {
        o.ref = dir.path() / "missing.wav";
        const Result r = render(o);
        CHECK(is_one_line_error(r));
        CHECK(contains(r.err, "missing.wav"));
        CHECK_FALSE(std::filesystem::exists(o.output));
    }
    SUBCASE("正しい式なら成功する（上の失敗が入力のせいであることの確認）") {
        const Result r = render(o);
        CHECK(r.code == 0);
        CHECK(wav_data(o.output).size() == 100);
    }
}

TEST_CASE("RC8: 上限を超える長さは 1 行のエラー") {
    fx::TempDir dir;
    const auto expr = dir.path() / "t.txt";
    RenderOptions o;
    o.input = expr;
    o.output = dir.path() / "out.wav";
    o.rate = 96000;

    SUBCASE("--duration が長すぎる") {
        write_text(expr, "t");
        o.duration = 30000.0;  // 2.88e9 サンプル > 2^31 - 1
        const Result r = render(o);
        CHECK(is_one_line_error(r));
        CHECK(contains(r.err, "2147483647"));
        CHECK_FALSE(std::filesystem::exists(o.output));
    }
    SUBCASE("式の t<N が上限を超える") {
        write_text(expr, "t<4000000000?t:128");
        const Result r = render(o);
        CHECK(is_one_line_error(r));
        CHECK(contains(r.err, "2147483647"));
    }
}

TEST_CASE("RC9: render の情報は stderr にだけ出す") {
    fx::TempDir dir;
    const auto expr = dir.path() / "saw.txt";
    const std::string text = "t<16000?t*5:128\n";
    write_text(expr, text);
    RenderOptions o;
    o.input = expr;
    o.output = dir.path() / "saw.wav";

    SUBCASE("既定のレート") {
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(r.out.empty());
        CHECK(contains(r.err, "expression: " + std::to_string(text.size()) + " bytes, tables: 0"));
        CHECK(contains(r.err, "sample rate: 8000 Hz"));
        CHECK(contains(r.err, "samples: 16000"));
        CHECK(contains(r.err, "duration: 2.000 s"));
        CHECK(contains(r.err, "t<N"));
        CHECK(contains(r.err, "JavaScript semantics"));
        CHECK_FALSE(contains(r.err, "snr:"));
        const auto data = wav_data(o.output);
        REQUIRE(data.size() == 16000);
        CHECK(data[1] == 5);
        CHECK(data[100] == (500 & 255));
    }
    SUBCASE("--rate は WAV のヘッダと秒数に反映される") {
        o.rate = 16000;
        const Result r = render(o);
        REQUIRE(r.code == 0);
        CHECK(contains(r.err, "sample rate: 16000 Hz"));
        CHECK(contains(r.err, "duration: 1.000 s"));
        CHECK(w2b::decode_file(o.output).sample_rate == 16000);
    }
}

TEST_CASE("RC10: 参照をアップサンプルする場合も，書き出す長さぶんを比べる") {
    fx::TempDir dir;
    const auto tone = make_test_tone(dir, 4000);  // 4000 Hz・1 秒．96000 Hz にすると 24 倍
    EncodeOptions e;
    e.input = tone;
    e.output = dir.path() / "up.beat.txt";
    e.rate = 96000;
    REQUIRE(encode(e).code == 0);
    RenderOptions o;
    o.input = e.output;
    o.output = dir.path() / "back.wav";
    o.rate = 96000;
    o.ref = tone;
    o.duration = 0.0101;  // 970 サンプル（24 の倍数でない）

    const Result r = render(o);

    REQUIRE(r.code == 0);
    CHECK(wav_data(o.output).size() == 970);
    CHECK(contains(r.err, "compared 970 samples"));
    CHECK_FALSE(contains(r.err, "shorter"));
}
