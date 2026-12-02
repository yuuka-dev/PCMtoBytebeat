// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

#include "beat/ir.hpp"
#include "beat/parse.hpp"
#include "cli/args.hpp"
#include "cli/commands.hpp"
#include "distill/score.hpp"
#include "distill/transcribe.hpp"
#include "distill_fixtures.hpp"
#include "fixtures.hpp"
#include "render/render.hpp"

using w2b::Command;
using w2b::Dialect;
using w2b::DistillOptions;
using w2b::parse_args;
using w2b::run_distill;
using w2b::UsageError;
using namespace w2b::distill;

namespace {

constexpr std::uint32_t kTick = 1000;  // 8000 Hz・120 BPM の 16 分音符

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

struct Result {
    int code;
    std::string out;
    std::string err;
};

Result distill(const DistillOptions& options) {
    std::ostringstream out;
    std::ostringstream err;
    const int code = run_distill(options, out, err);
    return {code, out.str(), err.str()};
}

bool is_one_line_error(const Result& r) {
    return r.code == 1 && r.err.rfind("error:", 0) == 0 && std::count(r.err.begin(), r.err.end(), '\n') == 1;
}

// フィクスチャの曲を times 回くり返した音（折り返し雑音なし）を，16bit モノラルの WAV に書く．
std::filesystem::path make_song_wav(const fx::TempDir& dir, std::size_t times) {
    const Song phrase = dfx::fixture_song(kTick);
    Song song = phrase;
    for (std::size_t i = 1; i < times; ++i) {
        for (std::size_t c = 0; c < song.pitched.size(); ++c) {
            song.pitched[c].insert(song.pitched[c].end(), phrase.pitched[c].begin(), phrase.pitched[c].end());
        }
        song.noise.insert(song.noise.end(), phrase.noise.begin(), phrase.noise.end());
    }
    const auto path = dir.path() / "song.wav";
    fx::write_wav_pcm16(path, fx::to_pcm16(dfx::render_clean(song)), 8000, 1);
    return path;
}

// 式を count サンプルぶん鳴らした音．
std::vector<float> play(const w2b::ir::Program& program, std::uint64_t count) {
    const std::vector<std::uint8_t> bytes = w2b::render_bytes(program, count);
    std::vector<float> audio(bytes.size());
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        audio[i] = (static_cast<float>(bytes[i]) - 128.0f) / 128.0f;
    }
    return audio;
}

std::set<int> upper_notes(const Song& song, std::size_t s) {
    std::set<int> notes;
    for (std::size_t c = 0; c < 2; ++c) {
        if (song.pitched[c][s].level > 0) {
            notes.insert(song.pitched[c][s].note);
        }
    }
    return notes;
}

// 期待の楽譜と合っているステップの割合（上の 2 声は組として，低音は休符どうしか同じ音）．短いほうの長さで比べる．
struct Accuracy {
    double upper = 0.0;
    double bass = 0.0;
};

Accuracy accuracy(const Song& expected, const Song& got) {
    const std::size_t steps = std::min(expected.noise.size(), got.noise.size());
    std::size_t upper = 0;
    std::size_t bass = 0;
    for (std::size_t s = 0; s < steps; ++s) {
        upper += (upper_notes(expected, s) == upper_notes(got, s)) ? 1 : 0;
        const Step e = expected.pitched[2][s];
        const Step g = got.pitched[2][s];
        bass += ((e.level == 0 && g.level == 0) || (e.level > 0 && g.level > 0 && e.note == g.note)) ? 1 : 0;
    }
    return {static_cast<double>(upper) / static_cast<double>(steps),
            static_cast<double>(bass) / static_cast<double>(steps)};
}

}  // namespace

TEST_CASE("DC1: distill の引数の既定値と各オプション") {
    {
        const Command cmd = parse_args(std::vector<std::string>{"distill", "a.wav", "-o", "o.txt"});
        REQUIRE(std::holds_alternative<DistillOptions>(cmd));
        const auto& o = std::get<DistillOptions>(cmd);
        CHECK(o.input == std::filesystem::path("a.wav"));
        CHECK(o.output == std::filesystem::path("o.txt"));
        CHECK_FALSE(o.to_stdout);
        CHECK(o.rate == 8000);
        CHECK(o.dialect == Dialect::Js);
        CHECK(o.start == 0.0);
        CHECK_FALSE(o.duration.has_value());
        CHECK_FALSE(o.bpm.has_value());
        CHECK_FALSE(o.loop);
        CHECK_FALSE(o.detect_loop);
        CHECK(o.tolerance == 0);
        CHECK(o.style == w2b::distill::Style::Chiptune);
    }
    {
        const Command cmd = parse_args(std::vector<std::string>{"distill", "a.wav", "-o", "o.txt", "--style", "melody"});
        REQUIRE(std::holds_alternative<DistillOptions>(cmd));
        CHECK(std::get<DistillOptions>(cmd).style == w2b::distill::Style::Melody);
    }
    {
        const Command cmd = parse_args(std::vector<std::string>{"distill", "--style", "rhythm", "a.wav", "-o", "-"});
        REQUIRE(std::holds_alternative<DistillOptions>(cmd));
        CHECK(std::get<DistillOptions>(cmd).style == w2b::distill::Style::Rhythm);
    }
    CHECK(contains(w2b::usage_text(), "--style chiptune|melody|rhythm"));
    {
        const Command cmd = parse_args(std::vector<std::string>{
            "distill", "--rate", "11025", "--dialect", "c", "--start", "1.5", "--duration", "30", "--bpm", "128.5",
            "--loop", "--detect-loop", "--tolerance", "2", "-o", "-", "a.mp3"});
        REQUIRE(std::holds_alternative<DistillOptions>(cmd));
        const auto& o = std::get<DistillOptions>(cmd);
        CHECK(o.input == std::filesystem::path("a.mp3"));
        CHECK(o.to_stdout);
        CHECK(o.rate == 11025);
        CHECK(o.dialect == Dialect::C);
        CHECK(o.start == 1.5);
        CHECK(o.duration == std::optional<double>(30.0));
        CHECK(o.bpm == std::optional<double>(128.5));
        CHECK(o.loop);
        CHECK(o.detect_loop);
        CHECK(o.tolerance == 2);
    }
    CHECK(contains(w2b::usage_text(), "wav2beat distill"));
    CHECK(contains(w2b::usage_text(), "--detect-loop"));
}

TEST_CASE("DC2: distill の不正な引数は 1 行の UsageError になる") {
    const std::vector<std::vector<std::string>> cases = {
        {"distill"},
        {"distill", "a.wav"},
        {"distill", "-o", "o.txt"},
        {"distill", "a.wav", "b.wav", "-o", "o.txt"},
        {"distill", "a.wav", "-o", "o.txt", "--rate", "3999"},
        {"distill", "a.wav", "-o", "o.txt", "--rate", "48001"},
        {"distill", "a.wav", "-o", "o.txt", "--rate", "x"},
        {"distill", "a.wav", "-o", "o.txt", "--dialect", "py"},
        {"distill", "a.wav", "-o", "o.txt", "--start", "-1"},
        {"distill", "a.wav", "-o", "o.txt", "--duration", "0"},
        {"distill", "a.wav", "-o", "o.txt", "--bpm", "0"},
        {"distill", "a.wav", "-o", "o.txt", "--bpm", "19"},
        {"distill", "a.wav", "-o", "o.txt", "--bpm", "401"},
        {"distill", "a.wav", "-o", "o.txt", "--bpm", "fast"},
        {"distill", "a.wav", "-o", "o.txt", "--bpm"},
        {"distill", "a.wav", "-o", "o.txt", "--tolerance", "9"},
        {"distill", "a.wav", "-o", "o.txt", "--tolerance", "-1"},
        {"distill", "a.wav", "-o", "o.txt", "--tolerance", "1.5"},
        {"distill", "a.wav", "-o", "o.txt", "--style", "jazz"},
        {"distill", "a.wav", "-o", "o.txt", "--style"},
        {"distill", "a.wav", "-o", "o.txt", "--bits", "8"},
        {"distill", "a.wav", "-o", "o.txt", "--wat"},
    };
    for (const auto& args : cases) {
        CAPTURE(args.back());
        const std::string message = usage_error_of(args);
        CHECK_FALSE(message.empty());
        CHECK(message.find('\n') == std::string::npos);
    }
}

TEST_CASE("DC3: 曲の WAV を式にして鳴らすと，元の楽譜がほぼ戻る") {
    const fx::TempDir dir;
    const Song song = dfx::fixture_song(kTick);
    DistillOptions o;
    o.input = make_song_wav(dir, 1);
    o.output = dir.path() / "song.beat.txt";
    o.bpm = 120.0;

    const Result r = distill(o);

    REQUIRE(r.code == 0);
    CHECK(r.out.empty());
    const std::string text = read_file(o.output);
    CHECK(text.size() > 500);
    CHECK(text.size() < 3000);
    CHECK(text.find('\n') == std::string::npos);

    // 式を鳴らして採譜し直し，元の楽譜と比べる．
    const w2b::ir::Program program = w2b::parse_expression(text);
    const auto length = w2b::guarded_length(program);
    REQUIRE(length.has_value());
    CHECK(*length % kTick == 0);
    CHECK(*length >= 63 * kTick);  // 格子の位置の推定しだいで，最後の 1 ステップが落ちることがある
    CHECK(*length <= 64 * kTick);
    const Song again = transcribe(play(program, *length), 8000, Grid{static_cast<double>(kTick), 0.0});
    const Accuracy a = accuracy(song, again);
    CHECK(a.upper >= 0.90);
    CHECK(a.bass >= 0.90);
    MESSAGE("DC3: upper " << a.upper << ", bass " << a.bass << ", expression " << text.size() << " bytes");

    // DC5：stderr の内容．
    CHECK(contains(r.err, "mode: distill, style: chiptune, dialect: js, loop: off\n"));
    CHECK(contains(r.err, "sample rate: 8000 Hz, tempo: 120.00 BPM, tick: 1000 samples, steps: "));
    CHECK_FALSE(contains(r.err, "estimated"));
    CHECK(contains(r.err, "patterns: notes "));
    CHECK(contains(r.err, "score: key C major, in key 100.0 %, semitone clashes "));
    CHECK(contains(r.err, "expression: " + std::to_string(text.size()) + " bytes (table mode at 6 bits would be about "));
    CHECK(contains(r.err, "verify: ok"));
    CHECK(contains(r.err, "chroma match: "));
    CHECK(contains(r.err, " %"));
    CHECK(contains(r.err, "time: "));
    CHECK(contains(r.err, "note: this is an approximation; tuning error is at most 8 cents\n"));
    CHECK_FALSE(contains(r.err, "loop: found"));
    CHECK_FALSE(contains(r.err, "set the player's sample rate"));
}

TEST_CASE("DC4: テンポの推定，c 方言，--loop，-o -") {
    const fx::TempDir dir;
    DistillOptions o;
    o.input = make_song_wav(dir, 1);
    o.to_stdout = true;
    o.dialect = Dialect::C;
    o.loop = true;

    const Result r = distill(o);

    REQUIRE(r.code == 0);
    // 式は out にだけ出る（末尾に改行なし）．
    CHECK(r.out.size() > 500);
    CHECK(r.out.find('\n') == std::string::npos);
    CHECK_FALSE(contains(r.out, ".charCodeAt("));
    const w2b::ir::Program program = w2b::parse_expression(r.out);
    CHECK(w2b::guarded_length(program) == std::nullopt);  // ループの式にはガードが無い
    // テンポを与えなければ推定する（フィクスチャは 120 BPM）．
    CHECK(contains(r.err, "tempo: 120."));
    CHECK(contains(r.err, "(estimated; use --bpm to override)"));
    CHECK(contains(r.err, "mode: distill, style: chiptune, dialect: c, loop: on\n"));
}

TEST_CASE("DC9: --style melody は旋律だけの 1 行式を出す") {
    const fx::TempDir dir;
    const Song song = dfx::fixture_song(kTick);
    DistillOptions o;
    o.input = make_song_wav(dir, 1);
    o.output = dir.path() / "melody.beat.txt";
    o.bpm = 120.0;
    o.style = w2b::distill::Style::Melody;

    const Result r = distill(o);

    REQUIRE(r.code == 0);
    const std::string text = read_file(o.output);
    // 表は 1 ステップ 1 文字（64 文字前後）で，式の固定部分は短い．
    CHECK(text.size() < 200);
    CHECK(contains(text, ".charCodeAt("));
    CHECK(text.find('\n') == std::string::npos);
    const w2b::ir::Program program = w2b::parse_expression(text);
    REQUIRE(program.tables.size() == 1);
    const auto length = w2b::guarded_length(program);
    REQUIRE(length.has_value());
    CHECK(*length % kTick == 0);

    // 式を鳴らして採譜し直すと，旋律（Ch0）の音名が戻る（オクターブは音域に寄せるので問わない）．
    const Song again = transcribe(play(program, *length), 8000, Grid{static_cast<double>(kTick), 0.0});
    std::size_t sounding = 0;
    std::size_t same = 0;
    for (std::size_t s = 0; s < again.noise.size(); ++s) {
        const Step expected = song.pitched[0][s];
        if (expected.level == 0) {
            continue;
        }
        ++sounding;
        const Step got = again.pitched[0][s];
        same += (got.level > 0 && got.note % 12 == expected.note % 12) ? 1 : 0;
    }
    MESSAGE("DC9: melody pitch classes " << same << " / " << sounding << ", expression " << text.size() << " bytes");
    // 採譜を 2 回通ることと，乗数が整数で音程が粗い（最大で約 24 セント）ことから，合格線は 8 割にしてある．
    CHECK(static_cast<double>(same) >= 0.8 * static_cast<double>(sounding));

    CHECK(contains(r.err, "mode: distill, style: melody, dialect: js, loop: off\n"));
    CHECK(contains(r.err, "melody: "));
    CHECK(contains(r.err, " steps sound, range "));
    CHECK_FALSE(contains(r.err, "patterns: notes "));
    CHECK(contains(r.err, "verify: ok"));
    CHECK(contains(r.err, "chroma match: "));
    CHECK(contains(r.err, "note: this is an approximation; tuning error is at most "));

    // c 方言とループ．
    o.dialect = Dialect::C;
    o.loop = true;
    o.to_stdout = true;
    const Result c = distill(o);
    REQUIRE(c.code == 0);
    CHECK_FALSE(contains(c.out, ".charCodeAt("));
    CHECK(w2b::guarded_length(w2b::parse_expression(c.out)) == std::nullopt);
}

TEST_CASE("DC10: --style rhythm は打楽器とベースの式を出す") {
    const fx::TempDir dir;
    DistillOptions o;
    o.input = make_song_wav(dir, 1);
    o.output = dir.path() / "rhythm.beat.txt";
    o.bpm = 120.0;
    o.style = w2b::distill::Style::Rhythm;

    const Result r = distill(o);

    REQUIRE(r.code == 0);
    const std::string text = read_file(o.output);
    CHECK(text.size() > 300);
    CHECK(text.size() < 2500);
    CHECK(text.find('\n') == std::string::npos);
    const w2b::ir::Program program = w2b::parse_expression(text);
    const auto length = w2b::guarded_length(program);
    REQUIRE(length.has_value());
    CHECK(*length % kTick == 0);

    // フィクスチャのノイズ（8 ステップの頭と真ん中）が，スネアかハットとして拾われている．
    CHECK(contains(r.err, "mode: distill, style: rhythm, dialect: js, loop: off\n"));
    CHECK(contains(r.err, "rhythm: kick "));
    CHECK(contains(r.err, " of 64 steps\n"));
    CHECK_FALSE(contains(r.err, ", snare 0, hat 0,"));
    CHECK(contains(r.err, "patterns: notes "));
    CHECK(contains(r.err, "verify: ok"));
    CHECK(contains(r.err, "note: this is an approximation; tuning error is at most 8 cents\n"));

    // 鳴らすと，低音（フィクスチャの Ch2）の音名が戻る．
    const Song song = dfx::fixture_song(kTick);
    const Song again = transcribe(play(program, *length), 8000, Grid{static_cast<double>(kTick), 0.0});
    std::size_t sounding = 0;
    std::size_t same = 0;
    for (std::size_t s = 0; s < again.noise.size(); ++s) {
        const Step expected = song.pitched[2][s];
        if (expected.level == 0) {
            continue;
        }
        ++sounding;
        // 矩形波のベースは，採譜し直すと低音か上の声のどちらかに入る．
        bool found = false;
        for (const auto& track : again.pitched) {
            found = found || (track[s].level > 0 && track[s].note % 12 == expected.note % 12);
        }
        same += found ? 1 : 0;
    }
    MESSAGE("DC10: bass pitch classes " << same << " / " << sounding << ", expression " << text.size() << " bytes");
    CHECK(static_cast<double>(same) >= 0.8 * static_cast<double>(sounding));

    // c 方言，ループ，許容誤差．
    o.dialect = Dialect::C;
    o.loop = true;
    o.tolerance = 2;
    o.to_stdout = true;
    const Result c = distill(o);
    REQUIRE(c.code == 0);
    CHECK_FALSE(contains(c.out, ".charCodeAt("));
    CHECK(w2b::guarded_length(w2b::parse_expression(c.out)) == std::nullopt);
    CHECK(c.out.size() <= text.size() + 600);  // c 方言は同じ表を参照の回数だけ書くぶん長いが，まとめたぶん縮む
}

TEST_CASE("DC4: --detect-loop は繰り返しを見つけて 1 周分だけを式にする") {
    const fx::TempDir dir;
    DistillOptions o;
    o.input = make_song_wav(dir, 3);  // 64 ステップ × 3
    o.output = dir.path() / "loop.beat.txt";
    o.bpm = 120.0;
    o.detect_loop = true;

    const Result r = distill(o);

    REQUIRE(r.code == 0);
    CHECK(contains(r.err, "loop: found a period of 64 steps"));
    CHECK(contains(r.err, "loop: on\n"));
    CHECK(contains(r.err, "steps: 64, "));
    CHECK(w2b::guarded_length(w2b::parse_expression(read_file(o.output))) == std::nullopt);

    // 繰り返しの無い入力では，全体を式にして，その旨を出す．
    DistillOptions once = o;
    once.input = make_song_wav(dir, 1);
    const Result r2 = distill(once);
    REQUIRE(r2.code == 0);
    CHECK(contains(r2.err, "loop: no repeating period found; kept the whole score\n"));
    CHECK(contains(r2.err, "loop: off\n"));
}

TEST_CASE("DC8: 44100 Hz の入力（リサンプルあり）と --tolerance") {
    const fx::TempDir dir;
    // 8000 Hz で作った曲を，サンプルを 5 回ずつ並べて 40000 Hz の WAV にする（中身は同じ曲）．
    const std::vector<float> base = dfx::render_clean(dfx::fixture_song(kTick));
    std::vector<float> wide;
    wide.reserve(base.size() * 5);
    for (const float v : base) {
        wide.insert(wide.end(), 5, v);
    }
    const auto path = dir.path() / "song40k.wav";
    fx::write_wav_pcm16(path, fx::to_pcm16(wide), 40000, 1);

    DistillOptions o;
    o.input = path;
    o.output = dir.path() / "o.txt";
    o.bpm = 120.0;
    o.tolerance = 2;

    const Result r = distill(o);

    REQUIRE(r.code == 0);
    CHECK(contains(r.err, "sample rate: 8000 Hz, tempo: 120.00 BPM, tick: 1000 samples, steps: "));
    CHECK(contains(r.err, "verify: ok"));
    const w2b::ir::Program program = w2b::parse_expression(read_file(o.output));
    const auto length = w2b::guarded_length(program);
    REQUIRE(length.has_value());
    // 許容誤差 2 でまとめても，鳴らして採譜し直した楽譜は元の曲から大きくは外れない．
    const Song again = transcribe(play(program, *length), 8000, Grid{static_cast<double>(kTick), 0.0});
    const Accuracy a = accuracy(dfx::fixture_song(kTick), again);
    CHECK(a.upper >= 0.6);
    CHECK(a.bass >= 0.6);
    MESSAGE("DC8: upper " << a.upper << ", bass " << a.bass);
}

TEST_CASE("DC6: distill の失敗は終了コード 1 で 1 行") {
    const fx::TempDir dir;
    const auto wav = make_song_wav(dir, 1);

    DistillOptions missing;
    missing.input = dir.path() / "nothing.wav";
    missing.output = dir.path() / "o.txt";
    CHECK(is_one_line_error(distill(missing)));

    DistillOptions no_dir;
    no_dir.input = wav;
    no_dir.output = dir.path() / "no" / "such" / "dir" / "o.txt";
    no_dir.bpm = 120.0;
    CHECK(is_one_line_error(distill(no_dir)));

    // 1 秒に満たない音声（テンポを決められない）．
    const auto tiny = dir.path() / "tiny.wav";
    fx::write_wav_pcm16(tiny, fx::to_pcm16(fx::sine(440.0, 0.5, 8000, 4000)), 8000, 1);
    DistillOptions short_input;
    short_input.input = tiny;
    short_input.output = dir.path() / "o.txt";
    CHECK(is_one_line_error(distill(short_input)));

    // 無音．
    const auto silent = dir.path() / "silent.wav";
    fx::write_wav_pcm16(silent, fx::to_pcm16(fx::constant(0.0f, 16000)), 8000, 1);
    DistillOptions silent_input;
    silent_input.input = silent;
    silent_input.output = dir.path() / "o.txt";
    CHECK(is_one_line_error(distill(silent_input)));

    // 範囲外の --start．
    DistillOptions late;
    late.input = wav;
    late.output = dir.path() / "o.txt";
    late.start = 100.0;
    CHECK(is_one_line_error(distill(late)));
}

TEST_CASE("DC7: 8000 Hz 以外では，プレイヤーのサンプルレートを合わせるよう知らせる") {
    const fx::TempDir dir;
    DistillOptions o;
    o.input = make_song_wav(dir, 1);
    o.output = dir.path() / "o.txt";
    o.rate = 11025;
    o.bpm = 120.0;

    const Result r = distill(o);

    REQUIRE(r.code == 0);
    CHECK(contains(r.err, "sample rate: 11025 Hz"));
    CHECK(contains(r.err, "note: set the player's sample rate to 11025 Hz\n"));
    CHECK(contains(r.err, "tuning error is at most "));
    const w2b::ir::Program program = w2b::parse_expression(read_file(o.output));
    CHECK(w2b::guarded_length(program).has_value());
}
