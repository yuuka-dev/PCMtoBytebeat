// SPDX-License-Identifier: GPL-3.0-or-later
#include "cli/commands.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <ostream>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "audio/decode.hpp"
#include "audio/normalize.hpp"
#include "audio/resample.hpp"
#include "encode/table.hpp"

namespace w2b {

namespace {

// 秒数を小数 3 桁で表す．
std::string seconds_text(double seconds) {
    std::ostringstream s;
    s << std::fixed << std::setprecision(3) << seconds;
    return s.str();
}

// --start / --duration の範囲を元のサンプルレートで切り出す．
std::span<const float> select_range(const DecodedAudio& audio, const EncodeOptions& options) {
    const double rate = audio.sample_rate;
    const double total = static_cast<double>(audio.mono.size());
    const double start = std::round(options.start * rate);
    if (start >= total) {
        throw std::runtime_error("--start (" + seconds_text(options.start) + " s) is beyond the end of the input (" +
                                 seconds_text(total / rate) + " s)");
    }
    double count = total - start;
    if (options.duration) {
        count = std::min(count, std::round(*options.duration * rate));
    }
    if (count < 1.0) {
        throw std::runtime_error("the selected range contains no samples");
    }
    return std::span<const float>(audio.mono).subspan(static_cast<std::size_t>(start),
                                                      static_cast<std::size_t>(count));
}

void write_expression(const EncodeOptions& options, const std::string& expr, std::ostream& out) {
    if (options.to_stdout) {
        out << expr;
        out.flush();
        if (!out) {
            // 閉じたパイプや満杯のディスクなど．書けていないのに成功扱いにしない．
            throw std::runtime_error("cannot write the expression to stdout");
        }
        return;
    }
    // 改行を変換させないためバイナリで開く．末尾に改行は付けない（ファイルサイズ = 式のバイト数）．
    std::ofstream f(options.output, std::ios::binary);
    if (!f) {
        throw std::runtime_error("cannot open output file: " + to_utf8(options.output));
    }
    f.write(expr.data(), static_cast<std::streamsize>(expr.size()));
    f.flush();
    if (!f) {
        throw std::runtime_error("cannot write output file: " + to_utf8(options.output));
    }
}

}  // namespace

int run_info(const InfoOptions& options, std::ostream& out, std::ostream& err) {
    try {
        const DecodedAudio audio = decode_file(options.input);
        const double seconds = static_cast<double>(audio.frames) / audio.sample_rate;
        out << "file: " << to_utf8(options.input) << "\n"
            << "format: " << format_name(audio.format) << "\n"
            << "sample rate: " << audio.sample_rate << " Hz\n"
            << "channels: " << audio.channels << "\n"
            << "frames: " << audio.frames << "\n"
            << "duration: " << seconds_text(seconds) << " s\n";
        out.flush();
        if (!out) {
            throw std::runtime_error("cannot write to stdout");
        }
        return 0;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return 1;
    }
}

int run_encode(const EncodeOptions& options, std::ostream& out, std::ostream& err) {
    try {
        const DecodedAudio audio = decode_file(options.input);
        const std::span<const float> range = select_range(audio, options);
        std::vector<float> resampled = resample(range, audio.sample_rate, options.rate);
        // 正規化はリサンプルの後に行う（リサンプルでピークが変わるため）．
        const double gain = options.normalize ? normalize_peak(resampled) : 1.0;
        const std::vector<std::uint8_t> codes = quantize(resampled, options.bits, options.dither);
        const ir::Program program = build_table_program(codes, options.bits, options.loop);

        // 出す前に必ず照合する：IR を全 t で評価した結果 == 量子化済み PCM．
        if (const auto bad = first_mismatch(program, codes, options.bits, options.loop)) {
            throw std::runtime_error("internal error: the expression does not reproduce the quantized PCM at t=" +
                                     std::to_string(*bad));
        }

        const std::string expr = emit(program, options.dialect);
        write_expression(options, expr, out);

        const double seconds = static_cast<double>(codes.size()) / options.rate;
        err << "mode: table, dialect: " << dialect_name(options.dialect) << ", bits: " << options.bits
            << ", dither: " << (options.dither == Dither::Tpdf ? "tpdf" : "none")
            << ", loop: " << (options.loop ? "on" : "off") << "\n"
            << "sample rate: " << options.rate << " Hz, samples: " << codes.size()
            << ", duration: " << seconds_text(seconds) << " s\n"
            << "expression: " << expr.size() << " bytes\n"
            << "verify: ok (IR output matches the quantized PCM for every t)\n"
            << "note: behavior for t >= 2^31 is not guaranteed\n";
        if (options.normalize) {
            std::ostringstream db;
            db << std::showpos << std::fixed << std::setprecision(1) << 20.0 * std::log10(gain);
            err << "normalize: on, gain: " << db.str() << " dB\n";
        }
        if (options.rate != 8000) {
            err << "note: set the player's sample rate to " << options.rate << " Hz\n";
        }
        if (expr.size() > kLargeExpressionBytes) {
            err << "warning: the expression is larger than 1 MiB; sharing it by URL from the player may not work\n";
        }
        return 0;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return 1;
    }
}

}  // namespace w2b
