// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

#include "beat/emit.hpp"
#include "beat/ir.hpp"
#include "beat/parse.hpp"
#include "distill/synth.hpp"
#include "distill_fixtures.hpp"
#include "render/render.hpp"

using namespace w2b::distill;

namespace {

// 楽譜どうしで違うステップの数（チャンネルごとに数える）．
std::size_t differences(const Song& a, const Song& b) {
    std::size_t count = 0;
    for (std::size_t c = 0; c < a.pitched.size(); ++c) {
        for (std::size_t s = 0; s < a.pitched[c].size(); ++s) {
            count += (a.pitched[c][s] == b.pitched[c][s]) ? 0 : 1;
        }
    }
    for (std::size_t s = 0; s < a.noise.size(); ++s) {
        count += (a.noise[s] == b.noise[s]) ? 0 : 1;
    }
    return count;
}

bool same_song(const Song& a, const Song& b) {
    return a.rate == b.rate && a.tick == b.tick && a.noise.size() == b.noise.size() && differences(a, b) == 0;
}

// IR を整数で評価しながら，「C の int で計算しても JS と同じ値になる範囲」に収まっているかを調べる．
//   - どの途中の値も int に収まる（C の符号付きオーバーフローは未定義動作）．
//   - `/` `%` `<<` `>>` の左辺は 0 以上，`/` `%` の右辺は正，シフト量は 0〜31（負数では JS と C で結果が違う）．
//   - テーブルは範囲内だけを引く．
// 評価器（ir::eval）は JS 意味論なので，往復テストだけでは c 方言でのずれを検出できない．
class CRangeChecker {
public:
    explicit CRangeChecker(const w2b::ir::Program& program) : program_(program) {}

    std::int64_t run(std::int64_t t) { return eval(program_.root.get(), t); }
    const std::string& problem() const { return problem_; }

private:
    std::int64_t in_int(std::int64_t v, const char* what) {
        if (v < -2147483648LL || v > 2147483647LL) {
            fail(what);
        }
        return v;
    }
    void fail(const char* what) {
        if (problem_.empty()) {
            problem_ = what;
        }
    }

    std::int64_t eval(const w2b::ir::Node* n, std::int64_t t) {
        using w2b::ir::Op;
        if (n->op == Op::Const) {
            return in_int(static_cast<std::int64_t>(n->value), "constant does not fit in int");
        }
        if (n->op == Op::T) {
            return t;
        }
        if (n->op == Op::Cond) {
            // C と JS のどちらも，選ばれなかった側は評価しない．
            return eval(n->a.get(), t) != 0 ? eval(n->b.get(), t) : eval(n->c.get(), t);
        }
        const std::int64_t a = eval(n->a.get(), t);
        if (n->op == Op::Index) {
            const std::string& table = program_.tables.at(n->table);
            if (a < 0 || a >= static_cast<std::int64_t>(table.size())) {
                fail("table index is out of range");
                return 0;
            }
            return static_cast<unsigned char>(table[static_cast<std::size_t>(a)]);
        }
        const std::int64_t b = eval(n->b.get(), t);
        switch (n->op) {
            case Op::Add:
                return in_int(a + b, "+ overflows int");
            case Op::Sub:
                return in_int(a - b, "- overflows int");
            case Op::Mul:
                return in_int(a * b, "* overflows int");
            case Op::Lt:
                return (a < b) ? 1 : 0;
            case Op::IDiv:
            case Op::Mod:
                if (a < 0 || b <= 0) {
                    fail("/ or % with a negative operand or a non-positive divisor");
                    return 0;
                }
                return (n->op == Op::IDiv) ? a / b : a % b;
            case Op::Shl:
            case Op::Shr:
                if (a < 0 || b < 0 || b > 31) {
                    fail("shift of a negative value or by an amount outside 0..31");
                    return 0;
                }
                return (n->op == Op::Shl) ? in_int(a << b, "<< overflows int") : a >> b;
            default:
                fail("unexpected node");
                return 0;
        }
    }

    const w2b::ir::Program& program_;
    std::string problem_;
};

}  // namespace

TEST_CASE("SY1: フィクスチャの曲の式は，全 t で参照シンセと一致する") {
    // tick 150 × 64 ステップ = 9600 サンプル（位相の折り返し 8192 をまたぐ）．
    const Song song = dfx::fixture_song(150);
    for (const bool loop : {false, true}) {
        CAPTURE(loop);

        const Distilled d = build_synth_program(song, 0, loop);

        CHECK(first_mismatch(d.program, song, loop) == std::nullopt);
        // 許容誤差 0 なら楽譜は変わらない．
        CHECK(same_song(d.song, song));
        CHECK(d.changed == 0);
        CHECK(d.levels.tolerance == 0);
        CHECK(d.levels.orders.size() == 4);
        for (const PatternSet& set : d.notes) {
            CHECK(set.tolerance == 0);
            CHECK(set.orders.size() == 1);
            CHECK(set.orders[0].size() == 8);
        }
    }
}

TEST_CASE("SY1: 違う楽譜の式とは食い違う（照合が働いている）") {
    const Song song = dfx::fixture_song(150);
    Song other = song;
    other.pitched[0][10] = Step{50, 3};
    const Distilled d = build_synth_program(other, 0, false);

    const auto bad = first_mismatch(d.program, song, false);

    REQUIRE(bad.has_value());
    CHECK(*bad >= 1500);  // ステップ 10 の中
    CHECK(*bad < 1650);
}

TEST_CASE("SY1: 8 の倍数でないステップ数でも一致する") {
    Song song = dfx::random_song(13, 90, 7);
    for (const bool loop : {false, true}) {
        CAPTURE(loop);
        const Distilled d = build_synth_program(song, 0, loop);
        CHECK(first_mismatch(d.program, song, loop) == std::nullopt);
        CHECK(same_song(d.song, song));
    }
}

TEST_CASE("SY2: 式をテキストにして読み直しても，参照シンセと一致する") {
    const Song song = dfx::fixture_song(150);
    for (const bool loop : {false, true}) {
        const Distilled d = build_synth_program(song, 0, loop);
        for (const w2b::Dialect dialect : {w2b::Dialect::Js, w2b::Dialect::C}) {
            CAPTURE(loop);
            CAPTURE(w2b::dialect_name(dialect));

            const std::string text = w2b::emit(d.program, dialect);
            const w2b::ir::Program parsed = w2b::parse_expression(text);

            CHECK(first_mismatch(parsed, song, loop) == std::nullopt);
            CHECK((text.find(".charCodeAt(") != std::string::npos) == (dialect == w2b::Dialect::Js));
            // 1 行の式（パーサが受け付ける文法に，関数定義や文は無い）．
            CHECK(text.find('\n') == std::string::npos);
        }
    }
}

TEST_CASE("SY3: 乱数の楽譜（全音程・全音量）でも一致する") {
    // 184 ステップ = 23 ブロック．音量の辞書は 4 トラック × 23 = 92 ブロックで，上限ちょうどに収まる．
    const Song song = dfx::random_song(184, 60, 2026);
    // 全音程・全音量が出ていること（フィクスチャの確認）．
    std::set<int> notes;
    std::set<int> levels;
    for (const auto& track : song.pitched) {
        for (const Step& step : track) {
            levels.insert(step.level);
            if (step.level > 0) {
                notes.insert(step.note);
            }
        }
    }
    REQUIRE(notes.size() == static_cast<std::size_t>(kNoteCount));
    REQUIRE(levels.size() == static_cast<std::size_t>(kLevelCount));

    for (const bool loop : {false, true}) {
        CAPTURE(loop);
        const Distilled d = build_synth_program(song, 0, loop);
        CHECK(first_mismatch(d.program, d.song, loop) == std::nullopt);
        CHECK(same_song(d.song, song));
    }
}

TEST_CASE("SY3: 許容誤差を付けると楽譜は変わるが，式は変わった後の楽譜と一致する") {
    const Song song = dfx::random_song(200, 60, 2026);

    const Distilled d = build_synth_program(song, 3, false);

    CHECK(first_mismatch(d.program, d.song, false) == std::nullopt);
    CHECK(d.changed > 0);
    CHECK(d.changed == differences(d.song, song));
    CHECK(step_count(d.song) == 200);  // 変わった後も正しい楽譜（休符の音程は 0）
    // 乱数の楽譜では元の楽譜とは一致しない．
    CHECK(first_mismatch(d.program, song, false).has_value());
}

TEST_CASE("SY3: 辞書が 92 パターンを超える楽譜は，パターン番号を 2 文字にして，まとめずに式にする") {
    // 200 ステップ = 25 ブロック．音量の辞書は 4 トラック × 25 = 100 ブロックで，乱数なのでほぼ全部が別のパターン．
    const Song song = dfx::random_song(200, 60, 2026);

    for (const bool loop : {false, true}) {
        CAPTURE(loop);
        const Distilled d = build_synth_program(song, 0, loop);

        CHECK(d.levels.pattern_count() > kMaxPatterns);
        CHECK(d.levels.id_chars == 2);
        CHECK(d.notes[0].id_chars == 1);
        CHECK(d.changed == 0);
        CHECK(same_song(d.song, song));
        CHECK(first_mismatch(d.program, song, loop) == std::nullopt);

        // テキストにして読み直しても同じ．途中の値は C の int でも同じになる範囲．
        const w2b::ir::Program parsed = w2b::parse_expression(w2b::emit(d.program, w2b::Dialect::C));
        CHECK(first_mismatch(parsed, song, loop) == std::nullopt);
        CRangeChecker checker(d.program);
        for (std::int64_t t = 0; t < 12000; t += 3) {
            checker.run(t);
        }
        CHECK(checker.problem() == "");
    }
}

TEST_CASE("SY4: 1 回再生の式は先頭が t<N のガードで，終わった後は 128") {
    const Song song = dfx::fixture_song(150);

    const Distilled once = build_synth_program(song, 0, false);
    const Distilled looped = build_synth_program(song, 0, true);

    CHECK(w2b::guarded_length(once.program) == std::optional<std::uint64_t>(9600));
    CHECK(w2b::guarded_length(looped.program) == std::nullopt);
    for (const double t : {9600.0, 9601.0, 20000.0, 2147483647.0}) {
        CHECK(w2b::ir::output_byte(w2b::ir::eval(once.program, t)) == 128);
    }
    // ループの式は 2 周目も楽譜どおり（位相は t で進むので，波形は 1 周目と同じとは限らない）．
    const ReferenceSynth synth(song);
    for (std::uint64_t t = 9600; t < 9600 + 3000; t += 7) {
        CHECK(w2b::ir::output_byte(w2b::ir::eval(looped.program, static_cast<double>(t))) == synth.byte(t, true));
    }
}

TEST_CASE("SY6: フィクスチャの曲の式は 2000 バイト以下（固定部分が膨らんでいない）") {
    const Distilled d = build_synth_program(dfx::fixture_song(1000), 0, false);

    const std::string js = w2b::emit(d.program, w2b::Dialect::Js);

    CHECK(js.size() <= 2000);
    MESSAGE("fixture expression (js): " << js.size() << " bytes");
}

TEST_CASE("SY7: 休符の位置だけが違うブロックは，同じ音程パターンを共有する") {
    // ブロック 0：音 40 を 8 ステップ鳴らす．ブロック 1：同じ音を 1 ステップおきに鳴らす．
    Song song = dfx::empty_song(16, 100);
    for (std::size_t s = 0; s < 8; ++s) {
        song.pitched[0][s] = Step{40, 2};
    }
    for (std::size_t s = 8; s < 16; s += 2) {
        song.pitched[0][s] = Step{40, 2};
    }

    const Distilled d = build_synth_program(song, 0, false);

    // Ch0 の音程パターンは 1 つ（休符は同じブロックの音で埋める）．音量パターンで鳴らし分ける．
    CHECK(d.notes[0].pattern_count() == 1);
    CHECK(same_song(d.song, song));
    CHECK(first_mismatch(d.program, song, false) == std::nullopt);
}

TEST_CASE("SY7: 1 ステップだけ違うブロックを許容誤差 1 でまとめると，変わるのはその 1 ステップ") {
    Song song = dfx::empty_song(16, 100);
    for (auto& step : song.pitched[0]) {
        step = Step{40, 2};
    }
    song.pitched[0][11] = Step{45, 2};

    const Distilled exact = build_synth_program(song, 0, false);
    CHECK(exact.changed == 0);
    CHECK(exact.notes[0].pattern_count() == 2);

    const Distilled merged = build_synth_program(song, 1, false);
    CHECK(merged.changed == 1);
    CHECK(merged.notes[0].pattern_count() == 1);
    CHECK(merged.song.pitched[0][11] == Step{40, 2});
    CHECK(first_mismatch(merged.program, merged.song, false) == std::nullopt);
}

TEST_CASE("SY9: ほかのサンプルレートでも，式は全 t で参照シンセと一致する") {
    struct Case {
        std::uint32_t rate;
        std::uint32_t tick;  // 64 ステップで位相の 1 周期（2^cycle_bits サンプル）を超える長さ
        int cycle_bits;
    };
    // 7950 Hz は音程テーブルに `"`（34）が入る（エスケープの確認を兼ねる）．
    for (const Case& c : {Case{4000, 70, 12}, Case{7950, 70, 12}, Case{11025, 150, 13}, Case{48000, 520, 15}}) {
        CAPTURE(c.rate);
        const Tuning tuning = make_tuning(c.rate);
        REQUIRE(tuning.cycle_bits == c.cycle_bits);
        REQUIRE(std::uint64_t{c.tick} * 64 > (std::uint64_t{1} << c.cycle_bits));
        if (c.rate == 7950) {
            REQUIRE(tuning.increments[0] == 34);
        }
        const Song song = dfx::fixture_song(c.tick, c.rate);

        for (const bool loop : {false, true}) {
            CAPTURE(loop);
            const Distilled d = build_synth_program(song, 0, loop);
            CHECK(first_mismatch(d.program, song, loop) == std::nullopt);
        }
        // テキストにして読み直しても同じ（c 方言）．
        const Distilled d = build_synth_program(song, 0, true);
        const w2b::ir::Program parsed = w2b::parse_expression(w2b::emit(d.program, w2b::Dialect::C));
        const ReferenceSynth synth(song);
        for (std::uint64_t t = 0; t < synth.total_samples() + 500; t += 13) {
            REQUIRE(w2b::ir::output_byte(w2b::ir::eval(parsed, static_cast<double>(t))) == synth.byte(t, true));
        }
    }
}

TEST_CASE("SY10: 範囲の検査そのものが働いている（C でずれる式を検出する）") {
    using namespace w2b::ir;
    const auto problem_of = [](NodePtr root, std::int64_t t_value) {
        Program program;
        program.tables.push_back("abc");
        program.root = std::move(root);
        CRangeChecker checker(program);
        checker.run(t_value);
        return checker.problem();
    };

    CHECK(problem_of(add(mul(t(), constant(3)), constant(1)), 1000) == "");
    CHECK(problem_of(shr(sub(constant(1), constant(2)), constant(1)), 0) != "");     // 負数の >>
    CHECK(problem_of(shl(t(), constant(32)), 1) != "");                              // シフト量 32
    CHECK(problem_of(shl(t(), constant(4)), 1 << 28) != "");                         // << で int を超える
    CHECK(problem_of(mul(t(), constant(126)), 2147483647) != "");                    // * で int を超える
    CHECK(problem_of(mod(sub(t(), constant(5)), constant(3)), 0) != "");             // 負数の %
    CHECK(problem_of(index(0, t()), 3) != "");                                       // 範囲外の添字
    CHECK(problem_of(cond(lt(t(), constant(3)), index(0, t()), constant(128)), 3) == "");  // ガードの内側は評価しない
}

TEST_CASE("SY10: 式の途中の値は，C の int で計算しても同じになる範囲に収まる（t が大きい所も）") {
    for (const std::uint32_t rate : {4000u, 8000u, 48000u}) {
        Song song = dfx::random_song(184, 211, 99);
        song.rate = rate;
        const ReferenceSynth synth(song);
        const std::uint64_t total = synth.total_samples();  // 38824

        for (const bool loop : {false, true}) {
            CAPTURE(rate);
            CAPTURE(loop);
            const Distilled d = build_synth_program(song, 0, loop);
            REQUIRE(same_song(d.song, song));
            CRangeChecker checker(d.program);

            const auto check = [&](std::uint64_t t) {
                const std::int64_t value = checker.run(static_cast<std::int64_t>(t));
                const auto byte = static_cast<std::uint8_t>(value & 255);
                // 整数での評価，JS 意味論の評価器，参照シンセの 3 つが同じ値．
                return byte == synth.byte(t, loop) &&
                       byte == w2b::ir::output_byte(w2b::ir::eval(d.program, static_cast<double>(t)));
            };

            bool all_equal = true;
            for (std::uint64_t t = 0; t < total + 300; t += 5) {
                all_equal = all_equal && check(t);
            }
            // t の保証範囲（2^31 未満）の上のほう．
            for (const std::uint64_t start : {std::uint64_t{1} << 30, (std::uint64_t{1} << 31) - 3000}) {
                for (std::uint64_t t = start; t < start + 3000; ++t) {
                    all_equal = all_equal && check(t);
                }
            }
            CHECK(all_equal);
            CHECK(checker.problem() == "");
        }
    }
}

TEST_CASE("SY8: 壊れた楽譜・不正な許容誤差は例外") {
    const Song song = dfx::fixture_song(150);
    CHECK_THROWS_AS(build_synth_program(Song{}, 0, false), std::invalid_argument);
    CHECK_THROWS_AS(build_synth_program(song, -1, false), std::invalid_argument);
    CHECK_THROWS_AS(build_synth_program(song, 9, false), std::invalid_argument);

    const Distilled d = build_synth_program(song, 0, false);
    CHECK_THROWS_AS(first_mismatch(d.program, Song{}, false), std::invalid_argument);
}
