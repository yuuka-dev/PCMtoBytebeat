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
            const std::string& v = value();
            if (!parse_uint(v, o.rate) || o.rate < kMinRate || o.rate > kMaxRate) {
                throw UsageError("invalid --rate '" + v + "' (expected an integer from 1000 to 96000)");
            }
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

}  // namespace

Command parse_args(std::span<const std::string> args) {
    if (args.empty()) {
        throw UsageError("no command given");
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
    throw UsageError("unknown command '" + command + "'");
}

std::string usage_text() {
    return "usage:\n"
           "  wav2beat info   <input>\n"
           "  wav2beat encode <input> -o <out.txt> [--mode table] [--rate 8000] [--bits 6|8]\n"
           "                  [--dialect js|c] [--start SEC] [--duration SEC] [--loop]\n"
           "                  [--dither none|tpdf] [--normalize]\n"
           "\n"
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
           "  --normalize  scale the audio so that its peak is full scale before quantizing\n";
}

}  // namespace w2b
