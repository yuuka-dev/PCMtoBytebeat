// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "beat/emit.hpp"
#include "beat/ir.hpp"
#include "beat/parse.hpp"
#include "distill/analysis.hpp"
#include "distill/rhythm.hpp"
#include "distill/score.hpp"
#include "render/render.hpp"

using namespace w2b::distill;

namespace {

RhythmScore empty_score(std::size_t steps, std::uint32_t tick, std::uint32_t rate = 8000) {
    RhythmScore score;
    score.rate = rate;
    score.tick = tick;
    score.bass.assign(steps, Step{});
    score.kick.assign(steps, 0);
    score.snare.assign(steps, 0);
    score.hat.assign(steps, 0);
    return score;
}

// 4 つ打ちのキック，2・4 拍のスネア，裏拍のハット，2 小節ごとに音が変わるベース（このテストのために書いたもの）．
RhythmScore beat_score(std::size_t steps, std::uint32_t tick, std::uint32_t rate = 8000) {
    static constexpr std::uint8_t kRoots[] = {9, 5, 12, 7};
    RhythmScore score = empty_score(steps, tick, rate);
    for (std::size_t s = 0; s < steps; ++s) {
        const std::size_t k = s % 16;
        score.kick[s] = static_cast<std::uint8_t>(k % 4 == 0 ? (k == 0 ? 3 : 2) : 0);
        score.snare[s] = static_cast<std::uint8_t>(k % 8 == 4 ? 3 : 0);
        score.hat[s] = static_cast<std::uint8_t>(k % 2 == 1 ? 1 : (k % 4 == 2 ? 2 : 0));
        if (k % 4 != 3) {
            const std::uint8_t root = kRoots[(s / 16) % 4];
            score.bass[s] = Step{static_cast<std::uint8_t>(k >= 8 ? root + 7 : root),
                                 static_cast<std::uint8_t>(k % 4 == 0 ? 3 : 2)};
        }
    }
    return score;
}

// 乱数の楽譜（シード固定）．全音程・全音量が出る．
RhythmScore random_score(std::size_t steps, std::uint32_t tick, std::uint32_t seed) {
    std::uint32_t state = seed;
    const auto next = [&state](std::uint32_t range) {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) % range;
    };
    RhythmScore score = empty_score(steps, tick);
    for (std::size_t s = 0; s < steps; ++s) {
        const auto level = static_cast<std::uint8_t>(next(4));
        const auto note = static_cast<std::uint8_t>(next(60));
        score.bass[s] = (level == 0) ? Step{} : Step{note, level};
        score.kick[s] = static_cast<std::uint8_t>(next(4));
        score.snare[s] = static_cast<std::uint8_t>(next(4));
        score.hat[s] = static_cast<std::uint8_t>(next(4));
    }
    return score;
}

// IR を t = 0..(全サンプル数 + 1 ステップ) で評価して，参照シンセと最初に食い違う t を返す．
std::optional<std::uint64_t> mismatch(const w2b::ir::Program& program, const RhythmScore& score, bool loop) {
    const RhythmSynth synth(score);
    const std::uint64_t end = synth.total_samples() + score.tick;
    for (std::uint64_t t = 0; t <= end; ++t) {
        if (w2b::ir::output_byte(w2b::ir::eval(program, static_cast<double>(t))) != synth.byte(t, loop)) {
            return t;
        }
    }
    return std::nullopt;
}

bool same_score(const RhythmScore& a, const RhythmScore& b) {
    return a.bass == b.bass && a.kick == b.kick && a.snare == b.snare && a.hat == b.hat;
}

// 手で組んだ解析結果（基準 1.0）．
Analysis blank(std::size_t steps) {
    Analysis analysis;
    analysis.rate = 8000;
    analysis.tick = 1000;
    analysis.steps.resize(steps);
    analysis.reference = 1.0;
    analysis.total_reference = 1.0;
    return analysis;
}

}  // namespace

TEST_CASE("RH1: リズムの式は，全 t で参照シンセと一致する") {
    for (const std::size_t steps : {std::size_t{32}, std::size_t{37}, std::size_t{1}}) {
        const RhythmScore score = beat_score(steps, 120);
        for (const bool loop : {false, true}) {
            CAPTURE(steps);
            CAPTURE(loop);
            const RhythmBuilt built = build_rhythm_program(score, 0, loop);
            CHECK(mismatch(built.program, score, loop) == std::nullopt);
            CHECK(same_score(built.score, score));
            CHECK(built.changed == 0);
        }
    }
    // 1 回再生の式は先頭が t<N のガードで，終わった後は 128．
    const RhythmScore score = beat_score(32, 120);
    CHECK(w2b::guarded_length(build_rhythm_program(score, 0, false).program) == std::optional<std::uint64_t>(32 * 120));
    CHECK(w2b::guarded_length(build_rhythm_program(score, 0, true).program) == std::nullopt);
    const RhythmSynth synth(score);
    CHECK(synth.total_samples() == 32 * 120);
    CHECK(synth.byte(32 * 120, false) == 128);
    CHECK(synth.byte(32 * 120 + 999, false) == 128);
}

TEST_CASE("RH1: 違う楽譜の式とは食い違う（照合が働いている）") {
    const RhythmScore a = beat_score(32, 120);
    RhythmScore b = a;
    b.hat[17] = static_cast<std::uint8_t>(b.hat[17] == 0 ? 1 : 0);
    CHECK(mismatch(build_rhythm_program(a, 0, false).program, b, false).has_value());
}

TEST_CASE("RH2: 式をテキストにして読み直しても，参照シンセと一致する") {
    const RhythmScore score = beat_score(32, 150);
    for (const bool loop : {false, true}) {
        const RhythmBuilt built = build_rhythm_program(score, 0, loop);
        for (const w2b::Dialect dialect : {w2b::Dialect::Js, w2b::Dialect::C}) {
            CAPTURE(loop);
            CAPTURE(w2b::dialect_name(dialect));
            const std::string text = w2b::emit(built.program, dialect);
            CHECK(mismatch(w2b::parse_expression(text), score, loop) == std::nullopt);
            CHECK((text.find(".charCodeAt(") != std::string::npos) == (dialect == w2b::Dialect::Js));
            CHECK(text.find('\n') == std::string::npos);
        }
    }
    const std::string js = w2b::emit(build_rhythm_program(score, 0, false).program, w2b::Dialect::Js);
    MESSAGE("rhythm fixture expression (js): " << js.size() << " bytes");
    CHECK(js.size() < 1500);  // 固定部分が膨らんでいない
}

TEST_CASE("RH3: 乱数の楽譜（全音程・全音量）でも一致し，許容誤差を付ければ変わった後の楽譜と一致する") {
    const RhythmScore score = random_score(96, 60, 2026);
    for (const bool loop : {false, true}) {
        const RhythmBuilt exact = build_rhythm_program(score, 0, loop);
        CHECK(mismatch(exact.program, score, loop) == std::nullopt);
    }
    const RhythmBuilt merged = build_rhythm_program(score, 3, false);
    CHECK(merged.changed > 0);
    CHECK_FALSE(same_score(merged.score, score));
    CHECK(step_count(merged.score) == 96);  // まとめた後も楽譜として正しい（休符の音程は 0 など）
    CHECK(mismatch(merged.program, merged.score, false) == std::nullopt);
    CHECK(merged.levels.pattern_count() < build_rhythm_program(score, 0, false).levels.pattern_count());
}

TEST_CASE("RH4: 全トラックが最大音量でも，出力は 2〜254 に収まる（折り返さない）") {
    RhythmScore score = empty_score(8, 200);
    for (std::size_t s = 0; s < 8; ++s) {
        score.bass[s] = Step{static_cast<std::uint8_t>(5 + 7 * s), 3};
        score.kick[s] = 3;
        score.snare[s] = 3;
        score.hat[s] = 3;
    }
    const RhythmSynth synth(score);
    int lowest = 255;
    int highest = 0;
    for (std::uint64_t t = 0; t < synth.total_samples(); ++t) {
        const int value = synth.byte(t, false);
        lowest = std::min(lowest, value);
        highest = std::max(highest, value);
    }
    CHECK(lowest >= 2);
    CHECK(highest <= 254);
    CHECK(highest - lowest > 150);  // 鳴ってはいる
    CHECK(3 * (kRhythmBassGain + kRhythmKickGain + kRhythmSnareGain + kRhythmHatGain) <= 126);

    // 全休符は 128 のまま．
    const RhythmScore silent = empty_score(8, 200);
    const RhythmSynth quiet(silent);
    for (std::uint64_t t = 0; t < quiet.total_samples(); ++t) {
        REQUIRE(quiet.byte(t, false) == 128);
    }
}

TEST_CASE("RH5: キックは高さが下がっていき，ハットはステップの最初の 1/4 だけ鳴る") {
    RhythmScore kick = empty_score(1, 1000);
    kick.kick[0] = 3;
    const RhythmSynth kick_synth(kick);
    // 128 をまたぐ回数（上下の切り替わり）を，前半と後半で数える．
    const auto crossings = [&](std::uint64_t from, std::uint64_t to) {
        int count = 0;
        for (std::uint64_t t = from + 1; t < to; ++t) {
            const bool before = kick_synth.byte(t - 1, false) > 128;
            const bool now = kick_synth.byte(t, false) > 128;
            count += (before != now) ? 1 : 0;
        }
        return count;
    };
    CHECK(crossings(0, 250) >= 4);
    CHECK(crossings(0, 250) > 2 * crossings(250, 500));
    // 鳴り始めは大きく，終わりに向けて小さくなる．
    CHECK(std::abs(kick_synth.byte(0, false) - 128) == 3 * kRhythmKickGain);
    CHECK(std::abs(kick_synth.byte(999, false) - 128) <= 1);

    RhythmScore hat = empty_score(1, 1000);
    hat.hat[0] = 3;
    const RhythmSynth hat_synth(hat);
    CHECK(std::abs(hat_synth.byte(0, false) - 128) == 3 * kRhythmHatGain);
    for (std::uint64_t t = 250; t < 1000; ++t) {
        REQUIRE(hat_synth.byte(t, false) == 128);
    }
    RhythmScore snare = empty_score(1, 1000);
    snare.snare[0] = 3;
    const RhythmSynth snare_synth(snare);
    CHECK(std::abs(snare_synth.byte(0, false) - 128) == 3 * kRhythmSnareGain);
    CHECK(std::abs(snare_synth.byte(500, false) - 128) == 3 * (kRhythmSnareGain / 2));  // 半分の所で半分の大きさ
}

TEST_CASE("RH6: ほかのサンプルレート・短いステップでも，式は参照シンセと一致する") {
    for (const std::uint32_t rate : {4000u, 11025u, 48000u}) {
        for (const std::uint32_t tick : {16u, 17u, 75u}) {
            CAPTURE(rate);
            CAPTURE(tick);
            const RhythmScore score = beat_score(20, tick, rate);
            for (const bool loop : {false, true}) {
                CHECK(mismatch(build_rhythm_program(score, 0, loop).program, score, loop) == std::nullopt);
            }
        }
    }
}

TEST_CASE("RH7: 解析の結果からリズムの楽譜を作る（低域の立ち上がり → キック，高域の雑音 → スネア・ハット）") {
    Analysis analysis = blank(64);
    for (std::size_t s = 0; s < 64; ++s) {
        StepFeatures& step = analysis.steps[s];
        step.low_energy = 0.01;
        step.noise_energy = 0.001;
        if (s % 8 == 0) {
            step.low_energy = 0.5;    // キック
        }
        if (s % 8 == 4) {
            step.noise_energy = 0.2;  // スネア（大きい雑音の立ち上がり）
        }
        if (s % 8 == 2 || s % 8 == 6) {
            step.noise_energy = 0.05;  // ハット（小さい立ち上がり）
        }
        // 低音：16 ステップごとに音が変わる．上の声に同じ音名を置く．
        const int root = (s / 16 % 2 == 0) ? 9 : 5;
        step.basses[0] = Candidate{root, 0.4};
        step.bass = step.basses[0];
        step.upper[0] = Candidate{root + 24, 0.8};
    }

    const RhythmScore score = arrange_rhythm(analysis);

    REQUIRE(step_count(score) == 64);
    CHECK(score.rate == 8000);
    CHECK(score.tick == 1000);
    for (std::size_t s = 0; s < 64; ++s) {
        CAPTURE(s);
        CHECK((score.kick[s] > 0) == (s % 8 == 0));
        CHECK((score.snare[s] > 0) == (s % 8 == 4));
        CHECK((score.hat[s] > 0) == (s % 8 == 2 || s % 8 == 6));
        CHECK(score.bass[s].note == ((s / 16 % 2 == 0) ? 9 : 5));
        CHECK(score.bass[s].level >= 2);  // ベースは大きめに見積もる（0.4 × 2 → 音量 3）
    }
    CHECK(score.kick[8] == 3);
    CHECK(score.snare[4] == 3);

    // 無音は全休符．
    Analysis silent = blank(8);
    silent.reference = 0.0;
    silent.total_reference = 0.0;
    const RhythmScore none = arrange_rhythm(silent);
    REQUIRE(none.bass.size() == 8);
    for (std::size_t s = 0; s < 8; ++s) {
        CHECK(none.bass[s] == Step{});
        CHECK(none.kick[s] == 0);
        CHECK(none.snare[s] == 0);
        CHECK(none.hat[s] == 0);
    }
}

TEST_CASE("RH8: 壊れた楽譜・不正な許容誤差は例外") {
    const RhythmScore good = beat_score(16, 100);
    CHECK_THROWS_AS(build_rhythm_program(good, -1, false), std::invalid_argument);
    CHECK_THROWS_AS(build_rhythm_program(good, 9, false), std::invalid_argument);
    CHECK_THROWS_AS(build_rhythm_program(empty_score(0, 100), 0, false), std::invalid_argument);
    CHECK_THROWS_AS(build_rhythm_program(empty_score(4, 0), 0, false), std::invalid_argument);
    CHECK_THROWS_AS(build_rhythm_program(empty_score(4, 100, 100), 0, false), std::invalid_argument);
    RhythmScore bad = good;
    bad.kick.pop_back();
    CHECK_THROWS_AS(step_count(bad), std::invalid_argument);
    bad = good;
    bad.snare[3] = 4;
    CHECK_THROWS_AS(step_count(bad), std::invalid_argument);
    bad = good;
    bad.bass[0] = Step{60, 1};
    CHECK_THROWS_AS(step_count(bad), std::invalid_argument);
    bad = good;
    bad.bass[3] = Step{5, 0};  // 休符なのに音程がある
    CHECK_THROWS_AS(step_count(bad), std::invalid_argument);
    CHECK_THROWS_AS(step_count(empty_score(3, 1u << 30)), std::invalid_argument);  // 2^31 サンプル以上
    CHECK_THROWS_AS(RhythmSynth{bad}, std::invalid_argument);
}
