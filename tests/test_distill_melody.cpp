// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "beat/emit.hpp"
#include "beat/ir.hpp"
#include "beat/parse.hpp"
#include "distill/analysis.hpp"
#include "distill/melody.hpp"
#include "distill/score.hpp"
#include "distill/style.hpp"
#include "distill/tempo.hpp"
#include "distill_fixtures.hpp"
#include "render/render.hpp"

using namespace w2b::distill;

namespace {

// 乗数の列から旋律を作る（0 は休符）．
MelodyLine line_of(std::vector<int> multipliers, std::uint32_t tick, int shift = 2, std::uint32_t rate = 8000) {
    MelodyLine line;
    line.rate = rate;
    line.tick = tick;
    line.shift = shift;
    for (const int m : multipliers) {
        line.multipliers.push_back(static_cast<std::uint8_t>(m == 0 ? kMelodyRest : m));
    }
    return line;
}

// IR を t = 0..(全サンプル数 + 1 ステップ) で評価して，参照シンセと最初に食い違う t を返す．
std::optional<std::uint64_t> mismatch(const w2b::ir::Program& program, const MelodyLine& line, bool loop) {
    const std::uint64_t end = static_cast<std::uint64_t>(line.multipliers.size() + 1) * line.tick;
    for (std::uint64_t t = 0; t <= end; ++t) {
        if (w2b::ir::output_byte(w2b::ir::eval(program, static_cast<double>(t))) != melody_byte(line, t, loop)) {
            return t;
        }
    }
    return std::nullopt;
}

// 手で組んだ解析結果：ステップごとに上の声の候補が 1 つ（0 は休符）．
Analysis analysis_of(const std::vector<int>& notes, std::uint32_t rate = 8000) {
    Analysis analysis;
    analysis.rate = rate;
    analysis.tick = 500;
    analysis.reference = 1.0;
    analysis.total_reference = 1.0;
    analysis.steps.resize(notes.size());
    for (std::size_t s = 0; s < notes.size(); ++s) {
        if (notes[s] != 0) {
            analysis.steps[s].upper[0] = Candidate{notes[s], 0.8};
        }
    }
    return analysis;
}

}  // namespace

TEST_CASE("ML1: 旋律の式は，全 t で参照シンセと一致する（休符，範囲の両端，ループ）") {
    const MelodyLine line = line_of({36, 64, 0, 126, 126, 0, 0, 91, 37, 125}, 173);
    for (const bool loop : {false, true}) {
        CAPTURE(loop);
        const w2b::ir::Program program = build_melody_program(line, loop);
        CHECK(mismatch(program, line, loop) == std::nullopt);
        CHECK(program.tables.size() == 1);
        CHECK(program.tables[0].size() == 10);
    }
    // 1 回再生なら，終わった後は 128．ループなら先頭に戻る．
    const std::uint64_t total = 10 * 173;
    CHECK(melody_byte(line, total, false) == 128);
    CHECK(melody_byte(line, total + 5000, false) == 128);
    CHECK(w2b::guarded_length(build_melody_program(line, false)) == std::optional<std::uint64_t>(total));
    CHECK(w2b::guarded_length(build_melody_program(line, true)) == std::nullopt);
    // 休符は 128．
    CHECK(melody_byte(line, 2 * 173 + 7, false) == 128);
}

TEST_CASE("ML1: 違う旋律の式とは食い違う（照合が働いている）") {
    const MelodyLine a = line_of({64, 64, 80, 80}, 100);
    const MelodyLine b = line_of({64, 64, 81, 80}, 100);
    CHECK(mismatch(build_melody_program(a, false), b, false).has_value());
}

TEST_CASE("ML2: 式をテキストにして読み直しても，参照シンセと一致する") {
    // 表にエスケープの要る文字（\ = 92）と，c 方言でトライグラフになりうる並び（?? = 63 63）を入れる．
    const MelodyLine line = line_of({92, 63, 63, 61, 0, 39, 96, 126, 36}, 97, 3);
    for (const bool loop : {false, true}) {
        const w2b::ir::Program program = build_melody_program(line, loop);
        for (const w2b::Dialect dialect : {w2b::Dialect::Js, w2b::Dialect::C}) {
            CAPTURE(loop);
            CAPTURE(w2b::dialect_name(dialect));
            const std::string text = w2b::emit(program, dialect);
            CHECK(mismatch(w2b::parse_expression(text), line, loop) == std::nullopt);
            CHECK((text.find(".charCodeAt(") != std::string::npos) == (dialect == w2b::Dialect::Js));
            CHECK(text.find('\n') == std::string::npos);
        }
    }
    // 1 行式：固定部分は短い（表 9 文字 + 100 バイト未満）．
    CHECK(w2b::emit(build_melody_program(line, false), w2b::Dialect::Js).size() < 9 + 100);
}

TEST_CASE("ML3: 乗数は周波数に比例し，のこぎり波の周期が合う") {
    const MelodyLine line = line_of({64, 64, 64, 64}, 400);  // S = 2，8000 Hz
    CHECK(melody_frequency(line, 64) == doctest::Approx(500.0));  // 64 × 8000 / 1024
    // 500 Hz は 16 サンプル周期．16 サンプルごとに同じ値で，その中では 16 ずつ上がる．
    for (std::uint64_t t = 0; t + 16 < 400; ++t) {
        CHECK(melody_byte(line, t, false) == melody_byte(line, t + 16, false));
    }
    CHECK(melody_byte(line, 0, false) == 0);
    CHECK(melody_byte(line, 1, false) == 16);
    CHECK(melody_byte(line, 15, false) == 240);
    // t が大きくても波形は切れない（t % 2^(S+8) で折り返しても下位 8 ビットは同じ）．
    const MelodyLine odd = line_of({77}, 5000);
    for (std::uint64_t t = 1000; t < 1100; ++t) {
        CHECK(melody_byte(odd, t, true) == static_cast<std::uint8_t>((t * 77) >> 2));
        CHECK(melody_byte(odd, t + 5000 * 1000, true) == static_cast<std::uint8_t>(((t + 5000 * 1000) * 77) >> 2));
    }
}

TEST_CASE("ML4: 解析の旋律を乗数にする（音域に入る音はそのまま，休符は休符）") {
    // 音 33 = A4（440 Hz）のまわりの旋律．
    const std::vector<int> notes = {33, 33, 35, 36, 0, 38, 40, 0, 0, 36, 33, 31};
    const MelodyLine line = arrange_melody(analysis_of(notes));

    REQUIRE(line.multipliers.size() == notes.size());
    CHECK(line.rate == 8000);
    CHECK(line.tick == 500);
    CHECK(line.moved == 0);
    CHECK(line.worst_cents < 25.0);
    CHECK(step_count(line) == notes.size());
    for (std::size_t s = 0; s < notes.size(); ++s) {
        CAPTURE(s);
        if (notes[s] == 0) {
            CHECK(line.multipliers[s] == kMelodyRest);
            continue;
        }
        REQUIRE(line.multipliers[s] >= kMelodyMinMultiplier);
        // 鳴る周波数が，平均律の周波数から 25 セント以内．
        const double cents = 1200.0 * std::log2(melody_frequency(line, line.multipliers[s]) /
                                                equal_temperament_frequency(notes[s]));
        CHECK(std::abs(cents) < 25.0);
    }
}

TEST_CASE("ML4: 音域に入らない音は，オクターブ単位で寄せる（音名は変わらない）") {
    // 2 オクターブ半を順に上がって下りる旋律（音 24〜52）：36〜126 の範囲（2 オクターブ弱）には入りきらない．
    const std::vector<int> notes = {24, 26, 28, 31, 33, 36, 38, 40, 43, 45, 48, 50, 52, 50, 48, 45};
    const MelodyLine line = arrange_melody(analysis_of(notes));

    CHECK(line.moved >= 1);
    std::size_t sounding = 0;
    for (std::size_t s = 0; s < notes.size(); ++s) {
        CAPTURE(s);
        REQUIRE(line.multipliers[s] <= kMelodyMaxMultiplier);
        if (line.multipliers[s] == kMelodyRest) {
            continue;
        }
        ++sounding;
        // オクターブを無視すれば，平均律から 25 セント以内（音名は変わらない）．
        const double octaves = std::log2(melody_frequency(line, line.multipliers[s]) /
                                         equal_temperament_frequency(notes[s]));
        CHECK(std::abs(1200.0 * (octaves - std::round(octaves))) < 25.0);
    }
    CHECK(sounding == notes.size());  // 順次進行なので，声部を選ぶ段階で落ちる音は無い
    CHECK(line.moved < notes.size());  // 寄せずに入る音もある
}

TEST_CASE("ML5: 無音は全休符．両端のサンプルレートでも式は参照シンセと一致し，途中の値は int に収まる") {
    const MelodyLine silent = arrange_melody(analysis_of({0, 0, 0, 0}));
    REQUIRE(silent.multipliers.size() == 4);
    for (const std::uint8_t m : silent.multipliers) {
        CHECK(m == kMelodyRest);
    }
    CHECK(mismatch(build_melody_program(silent, false), silent, false) == std::nullopt);

    for (const std::uint32_t rate : {4000u, 11025u, 48000u}) {
        CAPTURE(rate);
        const MelodyLine line = arrange_melody(analysis_of({24, 26, 28, 0, 33, 45, 57, 12}, rate));
        CHECK(line.shift >= 0);
        CHECK(line.shift <= kMelodyMaxShift);
        // (t % 2^(S+8)) × 乗数 は 2^31 未満（C の int で計算しても JS と同じ値になる）．
        CHECK(std::ldexp(1.0, line.shift + 8) * kMelodyMaxMultiplier < 2147483648.0);
        for (const bool loop : {false, true}) {
            CHECK(mismatch(build_melody_program(line, loop), line, loop) == std::nullopt);
        }
    }
}

TEST_CASE("ML6: 壊れた旋律は例外") {
    CHECK_THROWS_AS(build_melody_program(line_of({}, 100), false), std::invalid_argument);
    CHECK_THROWS_AS(build_melody_program(line_of({64}, 0), false), std::invalid_argument);
    CHECK_THROWS_AS(build_melody_program(line_of({64}, 100, -1), false), std::invalid_argument);
    CHECK_THROWS_AS(build_melody_program(line_of({64}, 100, kMelodyMaxShift + 1), false), std::invalid_argument);
    CHECK_THROWS_AS(build_melody_program(line_of({64}, 100, 2, 100), false), std::invalid_argument);
    MelodyLine bad = line_of({64}, 100);
    bad.multipliers[0] = 34;  // 印字できる範囲の外（" の文字コード）
    CHECK_THROWS_AS(step_count(bad), std::invalid_argument);
    bad.multipliers[0] = 127;
    CHECK_THROWS_AS(step_count(bad), std::invalid_argument);
    // 2^31 サンプル以上になる長さ．
    CHECK_THROWS_AS(step_count(line_of(std::vector<int>(3, 64), 1u << 30)), std::invalid_argument);
    CHECK(melody_byte(line_of({}, 100), 5, false) == 128);  // ステップが無ければ 128
}

TEST_CASE("ST1: スタイルの名前") {
    CHECK(std::string(style_name(Style::Chiptune)) == "chiptune");
    CHECK(std::string(style_name(Style::Melody)) == "melody");
    CHECK(std::string(style_name(Style::Rhythm)) == "rhythm");
    CHECK(style_from_name("rhythm") == std::optional<Style>(Style::Rhythm));
    CHECK(style_from_name("chiptune") == std::optional<Style>(Style::Chiptune));
    CHECK(style_from_name("melody") == std::optional<Style>(Style::Melody));
    CHECK(style_from_name("") == std::nullopt);
    CHECK(style_from_name("Melody") == std::nullopt);
}

TEST_CASE("ST2: どのスタイルの式も，全 t で参照シンセと一致する") {
    const Song song = dfx::fixture_song(250);
    const Analysis analysis = analyze(dfx::render_clean(song), 8000, Grid{250.0, 0.0});
    for (const Style style : {Style::Chiptune, Style::Melody, Style::Rhythm}) {
        for (const bool loop : {false, true}) {
            CAPTURE(style_name(style));
            CAPTURE(loop);
            const Arrangement arrangement = arrange(style, analysis, 0, loop);
            CHECK(arrangement.steps == 64);
            CHECK(arrangement.tick == 250);
            CHECK_FALSE(arrangement.report.empty());
            CHECK(arrangement.tuning_error_cents >= 0.0);
            CHECK(first_mismatch(arrangement) == std::nullopt);

            const std::vector<float> audio = render_reference(arrangement, 1000);
            REQUIRE(audio.size() == 1000);
            for (const float v : audio) {
                CHECK(v >= -1.0f);
                CHECK(v < 1.0f);
            }
            // 1 回再生なら，終わった後は無音（128）．
            if (!loop) {
                CHECK(arrangement.reference(64ull * 250 + 3) == 128);
            }
        }
    }
    CHECK_THROWS_AS(arrange(Style::Melody, Analysis{}, 0, false), std::invalid_argument);
    CHECK_THROWS_AS(arrange(Style::Chiptune, analysis, 9, false), std::invalid_argument);
    CHECK_THROWS_AS(arrange(Style::Rhythm, analysis, 9, false), std::invalid_argument);
}

TEST_CASE("ST3: 照合は，式と参照シンセの食い違いを見つける") {
    const Song song = dfx::fixture_song(250);
    const Analysis analysis = analyze(dfx::render_clean(song), 8000, Grid{250.0, 0.0});
    Arrangement arrangement = arrange(Style::Melody, analysis, 0, false);
    const auto original = arrangement.reference;
    arrangement.reference = [original](std::uint64_t t) {
        return static_cast<std::uint8_t>(t == 4321 ? original(t) ^ 1 : original(t));
    };
    CHECK(first_mismatch(arrangement) == std::optional<std::uint64_t>(4321));
}
