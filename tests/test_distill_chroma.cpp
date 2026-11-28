// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

#include "distill/chroma.hpp"
#include "distill/loop.hpp"
#include "distill/score.hpp"
#include "distill/synth.hpp"
#include "distill_fixtures.hpp"

using namespace w2b::distill;

namespace {

// 16 ステップの単旋律（Ch0，音 24〜35 の範囲）．shift だけ音程をずらせる．
Song melody(int shift, std::uint32_t tick = 800) {
    static constexpr int kNotes[16] = {24, 26, 28, 29, 31, 33, 35, 33, 31, 29, 28, 26, 24, 28, 31, 35};
    Song song = dfx::empty_song(16, tick);
    for (std::size_t s = 0; s < 16; ++s) {
        song.pitched[0][s] = Step{static_cast<std::uint8_t>(kNotes[s] + shift), 3};
    }
    return song;
}

std::vector<float> render_raw(const Song& song, bool loop, std::size_t steps) {
    return synth_audio(song, loop, static_cast<std::uint64_t>(steps) * song.tick);
}

// 3 声とも毎ステップ鳴る乱数の楽譜．
Song dense_random_song(std::size_t steps, std::uint32_t seed) {
    Song song = dfx::random_song(steps, 100, seed);
    for (auto& track : song.pitched) {
        for (Step& step : track) {
            if (step.level == 0) {
                step = Step{static_cast<std::uint8_t>(seed % 50), 1};
            }
        }
    }
    return song;
}

Song repeat(const Song& phrase, std::size_t times) {
    Song song = phrase;
    for (std::size_t i = 1; i < times; ++i) {
        for (std::size_t c = 0; c < song.pitched.size(); ++c) {
            song.pitched[c].insert(song.pitched[c].end(), phrase.pitched[c].begin(), phrase.pitched[c].end());
        }
        song.noise.insert(song.noise.end(), phrase.noise.begin(), phrase.noise.end());
    }
    return song;
}

}  // namespace

TEST_CASE("CH1: 同じ音どうしは 1，オクターブ違いは高く，半音違いは低い") {
    const Song song = melody(0);
    const Grid grid{800.0, 0.0};

    const ChromaMatch same = chroma_match(render_raw(song, false, 16), grid, song, false);
    CHECK(same.steps == 16);
    CHECK(same.score >= 0.99);

    const ChromaMatch octave = chroma_match(render_raw(melody(12), false, 16), grid, song, false);
    CHECK(octave.steps == 16);
    CHECK(octave.score >= 0.9);

    const ChromaMatch semitone = chroma_match(render_raw(melody(1), false, 16), grid, song, false);
    CHECK(semitone.steps == 16);
    CHECK(semitone.score <= 0.5);
}

TEST_CASE("CH1: 音色が違っても，同じ楽譜なら高い") {
    const Song song = dfx::fixture_song(1000);

    const ChromaMatch match = chroma_match(dfx::render_clean(song), Grid{1000.0, 0.0}, song, false);

    CHECK(match.steps == 64);
    CHECK(match.score >= 0.9);
    MESSAGE("CH1: clean vs synth " << match.score);
}

TEST_CASE("CH2: 元の音声が無音・短すぎるときは NaN で 0 ステップ") {
    const Song song = melody(0);
    const std::vector<float> silence(16 * 800, 0.0f);

    const ChromaMatch match = chroma_match(silence, Grid{800.0, 0.0}, song, false);
    CHECK(std::isnan(match.score));
    CHECK(match.steps == 0);

    const std::vector<float> tiny(100, 0.5f);
    const ChromaMatch too_short = chroma_match(tiny, Grid{800.0, 0.0}, song, false);
    CHECK(std::isnan(too_short.score));
    CHECK(too_short.steps == 0);
}

TEST_CASE("CH3: 無音のステップは数えない．格子の位置に合わせて比べる") {
    Song song = melody(0);
    for (std::size_t s = 4; s < 8; ++s) {
        song.pitched[0][s] = Step{};  // 4 ステップの休符
    }
    // 先頭に 250 サンプルの無音を足した音声を，offset 250 の格子で比べる．
    std::vector<float> audio(250, 0.0f);
    const std::vector<float> body = render_raw(song, false, 16);
    audio.insert(audio.end(), body.begin(), body.end());

    const ChromaMatch match = chroma_match(audio, Grid{800.0, 250.0}, song, false);

    CHECK(match.steps == 12);
    CHECK(match.score >= 0.99);
}

TEST_CASE("CH4: loop なら楽譜を繰り返して比べ，そうでなければ楽譜の長さまで") {
    const Song song = melody(0);
    // 音声は楽譜 2 周ぶん（位相は t で進むので，ループの式が鳴らす音そのもの）．
    const std::vector<float> audio = render_raw(song, true, 32);

    const ChromaMatch looped = chroma_match(audio, Grid{800.0, 0.0}, song, true);
    CHECK(looped.steps == 32);
    CHECK(looped.score >= 0.99);

    const ChromaMatch once = chroma_match(audio, Grid{800.0, 0.0}, song, false);
    CHECK(once.steps == 16);
    CHECK(once.score >= 0.99);
}

TEST_CASE("LP1: 同じフレーズの繰り返しは，その長さを周期として返す") {
    const Song phrase = dense_random_song(24, 5);
    const Song song = repeat(phrase, 3);

    const auto loop = find_loop(song);

    REQUIRE(loop.has_value());
    CHECK(loop->steps == 24);
    CHECK(loop->mismatch == 0.0);

    const Song cut = first_steps(song, loop->steps);
    CHECK(step_count(cut) == 24);
    CHECK(cut.pitched[1] == phrase.pitched[1]);
    CHECK(cut.noise == phrase.noise);
}

TEST_CASE("LP1: 1 割のステップが違っていても見つかる") {
    Song song = repeat(dense_random_song(24, 5), 3);
    // 7 ステップ（72 の約 1 割）の Ch0 の音を変える．
    for (const std::size_t s : {3u, 14u, 27u, 33u, 41u, 58u, 66u}) {
        song.pitched[0][s].note = static_cast<std::uint8_t>((song.pitched[0][s].note + 5) % kNoteCount);
    }

    const auto loop = find_loop(song);

    REQUIRE(loop.has_value());
    CHECK(loop->steps == 24);
    CHECK(loop->mismatch > 0.0);
    CHECK(loop->mismatch <= kMaxLoopMismatch);
}

TEST_CASE("LP1: 周期が 8 の倍数でなくても，1 周分をループの式にできる") {
    const Song song = repeat(dense_random_song(20, 11), 3);

    const auto loop = find_loop(song);

    REQUIRE(loop.has_value());
    CHECK(loop->steps == 20);
    const Song cut = first_steps(song, loop->steps);
    const Distilled d = build_synth_program(cut, 0, true);
    CHECK(first_mismatch(d.program, cut, true) == std::nullopt);
}

TEST_CASE("LP2: 繰り返しのない楽譜・短い楽譜・無音の楽譜では見つからない") {
    CHECK(find_loop(dense_random_song(120, 9)) == std::nullopt);
    CHECK(find_loop(dfx::random_song(120, 100, 9)) == std::nullopt);
    CHECK(find_loop(dense_random_song(31, 9)) == std::nullopt);  // 周期 16 を 2 回ぶんに満たない
    CHECK(find_loop(dfx::empty_song(200, 100)) == std::nullopt);
}

TEST_CASE("LP3: first_steps の範囲外は例外") {
    const Song song = dfx::fixture_song(100);
    CHECK(step_count(first_steps(song, 64)) == 64);
    CHECK(step_count(first_steps(song, 1)) == 1);
    CHECK_THROWS_AS(first_steps(song, 0), std::invalid_argument);
    CHECK_THROWS_AS(first_steps(song, 65), std::invalid_argument);
}
