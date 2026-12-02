// SPDX-License-Identifier: GPL-3.0-or-later
#include "cli/args.hpp"

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace w2b {

namespace {

constexpr std::uint32_t kMinRate = 1000;
constexpr std::uint32_t kMaxRate = 96000;

std::filesystem::path path_from_utf8(const std::string& s) {
    std::u8string u8(s.size(), u8'\0');
    std::memcpy(u8.data(), s.data(), s.size());
    return std::filesystem::path(u8);
}

// 文字列全体が有限の実数なら true．
bool parse_double(const std::string& s, double& out) {
    if (s.empty()) {
        return false;
    }
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end == s.c_str() + s.size() && std::isfinite(out);
}

// 文字列全体が符号なし整数なら true．
bool parse_uint(const std::string& s, std::uint32_t& out) {
    const char* first = s.data();
    const char* last = s.data() + s.size();
    const auto result = std::from_chars(first, last, out);
    return !s.empty() && result.ec == std::errc() && result.ptr == last;
}

// --rate の値．範囲外や数値でなければ UsageError．
std::uint32_t parse_rate(const std::string& v) {
    std::uint32_t rate = 0;
    if (!parse_uint(v, rate) || rate < kMinRate || rate > kMaxRate) {
        throw UsageError("invalid --rate '" + v + "' (expected an integer from 1000 to 96000)");
    }
    return rate;
}

InfoOptions parse_info(std::span<const std::string> args) {
    if (args.size() != 1) {
        throw UsageError("info takes exactly one input file");
    }
    return InfoOptions{path_from_utf8(args[0])};
}

EncodeOptions parse_encode(std::span<const std::string> args) {
    EncodeOptions o;
    bool have_input = false;
    bool have_output = false;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];

        // 値を取るオプションの値を読む．
        const auto value = [&]() -> const std::string& {
            if (i + 1 >= args.size()) {
                throw UsageError("missing value for " + arg);
            }
            return args[++i];
        };

        if (arg == "-o" || arg == "--output") {
            const std::string& v = value();
            have_output = true;
            o.to_stdout = (v == "-");
            o.output = o.to_stdout ? std::filesystem::path() : path_from_utf8(v);
        } else if (arg == "--mode") {
            const std::string& v = value();
            if (v == "notes" || v == "evolve") {
                throw UsageError("mode '" + v + "' is not implemented yet (only 'table' is available)");
            }
            if (v != "table") {
                throw UsageError("unknown mode '" + v + "' (expected: table)");
            }
        } else if (arg == "--rate") {
            o.rate = parse_rate(value());
        } else if (arg == "--bits") {
            const std::string& v = value();
            if (v == "6") {
                o.bits = 6;
            } else if (v == "8") {
                o.bits = 8;
            } else {
                throw UsageError("invalid --bits '" + v + "' (expected: 6 or 8)");
            }
        } else if (arg == "--dialect") {
            const std::string& v = value();
            if (v == "js") {
                o.dialect = Dialect::Js;
            } else if (v == "c") {
                o.dialect = Dialect::C;
            } else {
                throw UsageError("invalid --dialect '" + v + "' (expected: js or c)");
            }
        } else if (arg == "--dither") {
            const std::string& v = value();
            if (v == "none") {
                o.dither = Dither::None;
            } else if (v == "tpdf") {
                o.dither = Dither::Tpdf;
            } else {
                throw UsageError("invalid --dither '" + v + "' (expected: none or tpdf)");
            }
        } else if (arg == "--start") {
            const std::string& v = value();
            if (!parse_double(v, o.start) || o.start < 0.0) {
                throw UsageError("invalid --start '" + v + "' (expected seconds, 0 or more)");
            }
        } else if (arg == "--duration") {
            const std::string& v = value();
            double seconds = 0.0;
            if (!parse_double(v, seconds) || seconds <= 0.0) {
                throw UsageError("invalid --duration '" + v + "' (expected seconds, more than 0)");
            }
            o.duration = seconds;
        } else if (arg == "--loop") {
            o.loop = true;
        } else if (arg == "--normalize") {
            o.normalize = true;
        } else if (arg.size() > 1 && arg[0] == '-') {
            throw UsageError("unknown option '" + arg + "'");
        } else {
            if (have_input) {
                throw UsageError("encode takes exactly one input file");
            }
            have_input = true;
            o.input = path_from_utf8(arg);
        }
    }

    if (!have_input) {
        throw UsageError("encode needs an input file");
    }
    if (!have_output) {
        throw UsageError("encode needs -o <file> (use '-o -' for stdout)");
    }
    return o;
}

RenderOptions parse_render(std::span<const std::string> args) {
    RenderOptions o;
    bool have_input = false;
    bool have_output = false;
    bool have_ref_start = false;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];

        const auto value = [&]() -> const std::string& {
            if (i + 1 >= args.size()) {
                throw UsageError("missing value for " + arg);
            }
            return args[++i];
        };

        if (arg == "-o" || arg == "--output") {
            const std::string& v = value();
            if (v == "-") {
                throw UsageError("render cannot write the WAV to stdout (give -o <file.wav>)");
            }
            have_output = true;
            o.output = path_from_utf8(v);
        } else if (arg == "--rate") {
            o.rate = parse_rate(value());
        } else if (arg == "--duration") {
            const std::string& v = value();
            double seconds = 0.0;
            if (!parse_double(v, seconds) || seconds <= 0.0) {
                throw UsageError("invalid --duration '" + v + "' (expected seconds, more than 0)");
            }
            o.duration = seconds;
        } else if (arg == "--ref") {
            o.ref = path_from_utf8(value());
        } else if (arg == "--ref-start") {
            const std::string& v = value();
            if (!parse_double(v, o.ref_start) || o.ref_start < 0.0) {
                throw UsageError("invalid --ref-start '" + v + "' (expected seconds, 0 or more)");
            }
            have_ref_start = true;
        } else if (arg.size() > 1 && arg[0] == '-') {
            throw UsageError("unknown option '" + arg + "'");
        } else {
            if (have_input) {
                throw UsageError("render takes exactly one expression file");
            }
            have_input = true;
            o.input = path_from_utf8(arg);
        }
    }

    if (!have_input) {
        throw UsageError("render needs an expression file");
    }
    if (!have_output) {
        throw UsageError("render needs -o <file.wav>");
    }
    if (have_ref_start && !o.ref) {
        throw UsageError("--ref-start needs --ref");
    }
    return o;
}

DistillOptions parse_distill(std::span<const std::string> args) {
    DistillOptions o;
    bool have_input = false;
    bool have_output = false;

    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];

        const auto value = [&]() -> const std::string& {
            if (i + 1 >= args.size()) {
                throw UsageError("missing value for " + arg);
            }
            return args[++i];
        };

        if (arg == "-o" || arg == "--output") {
            const std::string& v = value();
            have_output = true;
            o.to_stdout = (v == "-");
            o.output = o.to_stdout ? std::filesystem::path() : path_from_utf8(v);
        } else if (arg == "--rate") {
            const std::string& v = value();
            std::uint32_t rate = 0;
            if (!parse_uint(v, rate) || rate < 4000 || rate > 48000) {
                throw UsageError("invalid --rate '" + v + "' (distill expects an integer from 4000 to 48000)");
            }
            o.rate = rate;
        } else if (arg == "--dialect") {
            const std::string& v = value();
            if (v == "js") {
                o.dialect = Dialect::Js;
            } else if (v == "c") {
                o.dialect = Dialect::C;
            } else {
                throw UsageError("invalid --dialect '" + v + "' (expected: js or c)");
            }
        } else if (arg == "--start") {
            const std::string& v = value();
            if (!parse_double(v, o.start) || o.start < 0.0) {
                throw UsageError("invalid --start '" + v + "' (expected seconds, 0 or more)");
            }
        } else if (arg == "--duration") {
            const std::string& v = value();
            double seconds = 0.0;
            if (!parse_double(v, seconds) || seconds <= 0.0) {
                throw UsageError("invalid --duration '" + v + "' (expected seconds, more than 0)");
            }
            o.duration = seconds;
        } else if (arg == "--bpm") {
            const std::string& v = value();
            double bpm = 0.0;
            if (!parse_double(v, bpm) || bpm < 20.0 || bpm > 400.0) {
                throw UsageError("invalid --bpm '" + v + "' (expected a number from 20 to 400)");
            }
            o.bpm = bpm;
        } else if (arg == "--tolerance") {
            const std::string& v = value();
            std::uint32_t tolerance = 0;
            if (!parse_uint(v, tolerance) || tolerance > 8) {
                throw UsageError("invalid --tolerance '" + v + "' (expected an integer from 0 to 8)");
            }
            o.tolerance = static_cast<int>(tolerance);
        } else if (arg == "--style") {
            const std::string& v = value();
            const std::optional<distill::Style> style = distill::style_from_name(v);
            if (!style) {
                throw UsageError("invalid --style '" + v + "' (expected: chiptune, melody or rhythm)");
            }
            o.style = *style;
        } else if (arg == "--loop") {
            o.loop = true;
        } else if (arg == "--detect-loop") {
            o.detect_loop = true;
        } else if (arg.size() > 1 && arg[0] == '-') {
            throw UsageError("unknown option '" + arg + "'");
        } else {
            if (have_input) {
                throw UsageError("distill takes exactly one input file");
            }
            have_input = true;
            o.input = path_from_utf8(arg);
        }
    }

    if (!have_input) {
        throw UsageError("distill needs an input file");
    }
    if (!have_output) {
        throw UsageError("distill needs -o <file> (use '-o -' for stdout)");
    }
    return o;
}

}  // namespace

Command parse_args(std::span<const std::string> args) {
    if (args.empty()) {
        return MenuOptions{std::nullopt, true};
    }
    const std::string& command = args[0];
    if (command == "--help" || command == "-h" || command == "help") {
        return HelpOptions{};
    }
    if (command == "info") {
        return parse_info(args.subspan(1));
    }
    if (command == "encode") {
        return parse_encode(args.subspan(1));
    }
    if (command == "render") {
        return parse_render(args.subspan(1));
    }
    if (command == "distill") {
        return parse_distill(args.subspan(1));
    }
    if (command == "menu") {
        if (args.size() > 2) {
            throw UsageError("menu takes at most one file");
        }
        MenuOptions o;
        if (args.size() == 2) {
            o.input = args[1];
        }
        return o;
    }
    // サブコマンドでない引数が 1 つだけなら，ファイルとみなしてメニューを開く（exe にファイルをドロップしたとき）．
    if (args.size() == 1 && !command.empty() && command[0] != '-') {
        return MenuOptions{command, true};
    }
    throw UsageError("unknown command '" + command + "'");
}

std::string usage_text() {
    return "usage:\n"
           "  wav2beat                      open the interactive menu (also: wav2beat <file>, wav2beat menu [file])\n"
           "  wav2beat info   <input>\n"
           "  wav2beat encode <input> -o <out.txt> [--mode table] [--rate 8000] [--bits 6|8]\n"
           "                  [--dialect js|c] [--start SEC] [--duration SEC] [--loop]\n"
           "                  [--dither none|tpdf] [--normalize]\n"
           "  wav2beat render <expr.txt> -o <out.wav> [--rate 8000] [--duration SEC]\n"
           "                  [--ref <input>] [--ref-start SEC]\n"
           "  wav2beat distill <input> -o <out.txt> [--style chiptune|melody|rhythm]\n"
           "                  [--rate 8000] [--dialect js|c] [--start SEC] [--duration SEC]\n"
           "                  [--bpm BPM] [--loop] [--detect-loop] [--tolerance 0..8]\n"
           "\n"
           "encode:\n"
           "  <input>      WAV, MP3 or FLAC file\n"
           "  -o <file>    where to write the expression ('-o -' writes it to stdout)\n"
           "  --rate       output sample rate in Hz, 1000..96000 (default 8000)\n"
           "  --bits       6: one character per sample, 8: four characters per three samples\n"
           "  --dialect    js: \"...\".charCodeAt(i) for Dollchan-style players (default)\n"
           "               c : \"...\"[i] for main(t){for(;;t++)putchar(EXPR);}\n"
           "  --start      start position in seconds (default 0)\n"
           "  --duration   length in seconds (default: to the end)\n"
           "  --loop       repeat forever instead of going silent after the last sample\n"
           "  --dither     none (default) or tpdf\n"
           "  --normalize  scale the audio so that its peak is full scale before quantizing\n"
           "\n"
           "render (evaluates an expression written by encode and writes 8-bit mono WAV):\n"
           "  -o <file>    where to write the WAV\n"
           "  --rate       sample rate the expression is played at (same value as encode --rate)\n"
           "  --duration   length in seconds (default: N of the top-level t<N guard, or the\n"
           "               length of --ref)\n"
           "  --ref        original audio; prints the SNR against it\n"
           "  --ref-start  where the expression starts in --ref, in seconds (same value as\n"
           "               encode --start)\n"
           "\n"
           "distill (transcribes the audio and writes a short, approximate expression):\n"
           "  -o <file>      where to write the expression ('-o -' writes it to stdout)\n"
           "  --style        chiptune: three voices and noise, played from pattern tables (default)\n"
           "                 melody  : the melody alone, as a one-line t*\"...\"[t/N] sawtooth\n"
           "                 rhythm  : kick, snare, hi-hat and bass, played from pattern tables\n"
           "  --rate         output sample rate in Hz, 4000..48000 (default 8000)\n"
           "  --dialect      js (default) or c, as for encode\n"
           "  --start        start position in seconds (default 0)\n"
           "  --duration     length in seconds (default: to the end)\n"
           "  --bpm          tempo; if omitted it is estimated (90..180) and printed\n"
           "  --loop         repeat forever instead of going silent after the last step\n"
           "  --detect-loop  look for a repeating period in the transcribed score and keep one\n"
           "                 cycle (implies --loop when a period is found)\n"
           "  --tolerance    steps per 8-step pattern that may differ when merging patterns\n"
           "                 (default 0: exact; larger values give a shorter expression;\n"
           "                 ignored by --style melody, which has no pattern tables)\n";
}

}  // namespace w2b
