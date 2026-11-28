// SPDX-License-Identifier: GPL-3.0-or-later
#include "cli/commands.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <optional>
#include <ostream>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "audio/compare.hpp"
#include "audio/decode.hpp"
#include "audio/normalize.hpp"
#include "audio/resample.hpp"
#include "audio/wav_write.hpp"
#include "beat/parse.hpp"
#include "distill/chroma.hpp"
#include "distill/loop.hpp"
#include "distill/synth.hpp"
#include "distill/tempo.hpp"
#include "distill/transcribe.hpp"
#include "encode/table.hpp"
#include "render/render.hpp"

namespace w2b {

namespace {

// 秒数を小数 3 桁で表す．
std::string seconds_text(double seconds) {
    std::ostringstream s;
    s << std::fixed << std::setprecision(3) << seconds;
    return s.str();
}

// start 秒から duration 秒ぶん（未指定なら最後まで）を，元のサンプルレートで切り出す．
// option_name はエラーメッセージに出す開始位置のオプション名（--start / --ref-start）．
std::span<const float> select_range(const DecodedAudio& audio, double start_seconds,
                                    std::optional<double> duration_seconds, const char* option_name) {
    const double rate = audio.sample_rate;
    const double total = static_cast<double>(audio.mono.size());
    const double start = std::round(start_seconds * rate);
    if (start >= total) {
        throw std::runtime_error(std::string(option_name) + " (" + seconds_text(start_seconds) +
                                 " s) is beyond the end of the input (" + seconds_text(total / rate) + " s)");
    }
    double count = total - start;
    if (duration_seconds) {
        count = std::min(count, std::round(*duration_seconds * rate));
    }
    if (count < 1.0) {
        throw std::runtime_error("the selected range contains no samples");
    }
    return std::span<const float>(audio.mono).subspan(static_cast<std::size_t>(start),
                                                      static_cast<std::size_t>(count));
}

// 小数 digits 桁の固定表記．show_sign なら正の値にも + を付ける．
std::string fixed_text(double value, int digits, bool show_sign) {
    std::ostringstream s;
    if (show_sign) {
        s << std::showpos;
    }
    s << std::fixed << std::setprecision(digits) << value;
    return s.str();
}

// SNR の表示：誤差 0 は inf，測れないときは n/a．
std::string snr_text(double snr_db) {
    if (std::isnan(snr_db)) {
        return "n/a";
    }
    if (std::isinf(snr_db)) {
        return "inf dB";
    }
    return fixed_text(snr_db, 1, false) + " dB";
}

// ファイル全体をバイナリで読む．
std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        throw std::runtime_error("cannot open expression file: " + to_utf8(path));
    }
    std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (f.bad()) {
        throw std::runtime_error("cannot read expression file: " + to_utf8(path));
    }
    return text;
}

// resample() が返す長さ：ceil(入力長 × out / in)．
std::uint64_t resampled_length(std::size_t input_length, std::uint32_t in_rate, std::uint32_t out_rate) {
    const std::uint64_t scaled = static_cast<std::uint64_t>(input_length) * out_rate;
    return (scaled + in_rate - 1) / in_rate;
}

void write_expression(bool to_stdout, const std::filesystem::path& output, const std::string& expr,
                      std::ostream& out) {
    if (to_stdout) {
        out << expr;
        out.flush();
        if (!out) {
            // 閉じたパイプや満杯のディスクなど．書けていないのに成功扱いにしない．
            throw std::runtime_error("cannot write the expression to stdout");
        }
        return;
    }
    // 改行を変換させないためバイナリで開く．末尾に改行は付けない（ファイルサイズ = 式のバイト数）．
    std::ofstream f(output, std::ios::binary);
    if (!f) {
        throw std::runtime_error("cannot open output file: " + to_utf8(output));
    }
    f.write(expr.data(), static_cast<std::streamsize>(expr.size()));
    f.flush();
    if (!f) {
        throw std::runtime_error("cannot write output file: " + to_utf8(output));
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
        const std::span<const float> range = select_range(audio, options.start, options.duration, "--start");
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
        write_expression(options.to_stdout, options.output, expr, out);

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

int run_render(const RenderOptions& options, std::ostream&, std::ostream& err) {
    try {
        const std::string text = read_text_file(options.input);
        const ir::Program program = parse_expression(text);

        // 参照は先に読む（読めなければ WAV を書く前に終わる）．
        std::optional<DecodedAudio> ref_audio;
        std::span<const float> ref_range;
        if (options.ref) {
            ref_audio = decode_file(*options.ref);
            ref_range = select_range(*ref_audio, options.ref_start, std::nullopt, "--ref-start");
        }

        // 書き出すサンプル数：--duration ＞ 式の根の t<N ＞ 参照の長さ．
        double wanted = 0.0;
        const char* length_source = "";
        if (options.duration) {
            wanted = std::round(*options.duration * options.rate);
            length_source = "--duration";
        } else if (const auto guarded = guarded_length(program)) {
            wanted = static_cast<double>(*guarded);
            length_source = "the t<N guard";
        } else if (ref_audio) {
            wanted = static_cast<double>(resampled_length(ref_range.size(), ref_audio->sample_rate, options.rate));
            length_source = "--ref";
        } else {
            throw std::runtime_error(
                "cannot tell how many samples to render (the expression has no top-level t<N guard): "
                "give --duration or --ref");
        }
        if (wanted < 1.0) {
            throw std::runtime_error("nothing to render (the length is 0 samples)");
        }
        if (wanted > static_cast<double>(kMaxRenderSamples)) {
            throw std::runtime_error("too many samples to render (the limit is " +
                                     std::to_string(kMaxRenderSamples) + ")");
        }
        const std::uint64_t count = static_cast<std::uint64_t>(wanted);

        const std::vector<std::uint8_t> bytes = render_bytes(program, count);

        // 参照信号：encode と同じ手順（切り出し → リサンプル）で作る．
        // 書き出す長さに当たる分だけを元のレートで切ってからリサンプルする
        // （encode --duration と同じく，切り口の先を無音として扱うため）．
        std::optional<Comparison> comparison;
        std::size_t overlap = 0;  // 参照と式の出力が重なるサンプル数
        if (ref_audio) {
            // 切り上げる：リサンプル後の長さが count を下回らない最小限の長さ
            // （切り捨てだと，アップサンプルのときに参照が count より短くなる）．
            // count は 2^31 未満，レートは 32bit なので，積は 64bit に収まる．
            const std::uint64_t source_wanted =
                (count * ref_audio->sample_rate + options.rate - 1) / options.rate;
            const std::size_t source_count = (source_wanted < ref_range.size())
                                                 ? static_cast<std::size_t>(source_wanted)
                                                 : ref_range.size();
            const std::vector<float> reference =
                resample(ref_range.first(source_count), ref_audio->sample_rate, options.rate);
            std::vector<float> rendered(bytes.size());
            for (std::size_t i = 0; i < bytes.size(); ++i) {
                rendered[i] = (static_cast<float>(bytes[i]) - 128.0f) / 128.0f;
            }
            comparison = compare(reference, rendered);
            overlap = std::min(reference.size(), rendered.size());
        }

        write_wav_u8(options.output, bytes, options.rate);

        const double seconds = static_cast<double>(count) / options.rate;
        err << "expression: " << text.size() << " bytes, tables: " << program.tables.size() << "\n"
            << "sample rate: " << options.rate << " Hz, samples: " << count << ", duration: "
            << seconds_text(seconds) << " s (length from " << length_source << ")\n";
        if (comparison) {
            err << "snr: " << snr_text(comparison->snr_db) << " (gain " << fixed_text(comparison->gain, 3, false)
                << ", offset " << fixed_text(comparison->offset, 3, true) << ", compared " << comparison->count
                << " samples)\n";
            if (overlap < count) {
                err << "note: the reference is shorter than the rendered audio; only the first " << overlap
                    << " samples were compared\n";
            }
            if (comparison->count < overlap) {
                err << "note: skipped " << (overlap - comparison->count)
                    << " samples that are not finite (NaN or inf) in the reference\n";
            }
        }
        err << "note: evaluated with JavaScript semantics\n";
        return 0;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return 1;
    }
}

int run_distill(const DistillOptions& options, std::ostream& out, std::ostream& err) {
    try {
        const auto started = std::chrono::steady_clock::now();

        const DecodedAudio audio = decode_file(options.input);
        const std::span<const float> range = select_range(audio, options.start, options.duration, "--start");
        const std::vector<float> resampled = resample(range, audio.sample_rate, options.rate);

        // 採譜：テンポとステップの位置 → ステップごとの音程・音量．
        const distill::Tempo tempo = distill::estimate_tempo(resampled, options.rate, options.bpm);
        distill::Song song = distill::transcribe(resampled, options.rate, tempo.grid);

        // 繰り返しが見つかったら 1 周分だけを式にして，ループさせる．
        bool loop = options.loop;
        std::optional<distill::LoopPoint> loop_point;
        if (options.detect_loop) {
            loop_point = distill::find_loop(song);
            if (loop_point) {
                song = distill::first_steps(song, loop_point->steps);
                loop = true;
            }
        }

        const distill::Distilled distilled = distill::build_synth_program(song, options.tolerance, loop);

        // 出す前に必ず照合する：IR を全 t で評価した結果 == 楽譜を参照シンセで鳴らした結果．
        if (const auto bad = distill::first_mismatch(distilled.program, distilled.song, loop)) {
            throw std::runtime_error("internal error: the expression does not reproduce the score at t=" +
                                     std::to_string(*bad));
        }

        const std::string expr = emit(distilled.program, options.dialect);
        // 式を書き出す前に計算しておく（ここで失敗したら，式を書いてから失敗扱いにならないように）．
        const distill::ChromaMatch chroma = distill::chroma_match(resampled, tempo.grid, distilled.song, loop);
        write_expression(options.to_stdout, options.output, expr, out);
        const std::size_t steps = distilled.song.noise.size();
        const double seconds = static_cast<double>(steps) * distilled.song.tick / options.rate;
        const double elapsed =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();

        // 音程テーブルの丸めによる，平均律からのずれの最大値（セント）．
        const distill::Tuning tuning = distill::make_tuning(options.rate);
        double worst_cents = 0.0;
        for (int note = 0; note < distill::kNoteCount; ++note) {
            const double cents = 1200.0 * std::log2(distill::note_frequency(tuning, options.rate, note) /
                                                    distill::equal_temperament_frequency(note));
            worst_cents = std::max(worst_cents, std::abs(cents));
        }

        err << "mode: distill, dialect: " << dialect_name(options.dialect) << ", loop: " << (loop ? "on" : "off")
            << "\n"
            << "sample rate: " << options.rate << " Hz, tempo: " << fixed_text(tempo.bpm, 2, false) << " BPM"
            << (tempo.estimated ? " (estimated; use --bpm to override)" : "") << ", tick: " << distilled.song.tick
            << " samples, steps: " << steps << ", duration: " << seconds_text(seconds) << " s\n";
        if (options.detect_loop) {
            if (loop_point) {
                err << "loop: found a period of " << loop_point->steps << " steps (mismatch "
                    << fixed_text(100.0 * loop_point->mismatch, 1, false) << " %); kept one cycle\n";
            } else {
                err << "loop: no repeating period found; kept the whole score\n";
            }
        }
        err << "patterns: notes " << distilled.notes[0].pattern_count() << " / "
            << distilled.notes[1].pattern_count() << " / " << distilled.notes[2].pattern_count() << ", levels "
            << distilled.levels.pattern_count() << " (changed " << distilled.changed << " steps)\n"
            << "expression: " << expr.size() << " bytes (table mode at 6 bits would be about "
            << static_cast<std::uint64_t>(steps) * distilled.song.tick << " bytes)\n"
            << "verify: ok (IR output matches the synthesized score for every t)\n";
        if (std::isnan(chroma.score)) {
            err << "chroma match: n/a\n";
        } else {
            err << "chroma match: " << fixed_text(100.0 * chroma.score, 1, false) << " % (" << chroma.steps
                << " steps)\n";
        }
        err << "time: " << fixed_text(elapsed, 1, false) << " s\n"
            << "note: this is an approximation; tuning error is at most " << fixed_text(std::ceil(worst_cents), 0, false)
            << " cents\n";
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
