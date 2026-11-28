// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "distill/score.hpp"
#include "distill/transcribe.hpp"
#include "distill_fixtures.hpp"
#include "fixtures.hpp"

using namespace w2b::distill;

namespace {

constexpr std::uint32_t kTick = 1000;  // 8000 Hz で 1 ステップ 125 ms（120 BPM の 16 分音符）

// 採譜の入力：折り返し雑音のない音（dfx::render_clean）．
std::vector<float> render(const Song& song) {
    return dfx::render_clean(song);
}

// 参照シンセの出力そのもの（8000 Hz の矩形波は折り返し雑音が多い）．
std::vector<float> render_raw(const Song& song) {
    return synth_audio(song, false, ReferenceSynth(song).total_samples());
}

// 楽譜を「倍音が 1/h の音色」で鳴らす．平均律から cents だけ高く，ステップの中で音量が減衰する．
// 参照シンセ（矩形波・三角波）とは違う音色でも採譜できることを確かめるためのもの．
std::vector<float> render_additive(const Song& song, double cents) {
    const std::size_t steps = step_count(song);
    std::vector<float> out(steps * song.tick, 0.0f);
    const double gains[3] = {0.22, 0.16, 0.28};
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t s = 0; s < steps; ++s) {
            const Step step = song.pitched[c][s];
            if (step.level == 0) {
                continue;
            }
            const double freq = equal_temperament_frequency(step.note) * std::pow(2.0, cents / 1200.0);
            const int harmonics = static_cast<int>(0.9 * (song.rate / 2.0) / freq);
            for (std::uint32_t i = 0; i < song.tick; ++i) {
                const double x = static_cast<double>(i) / song.tick;
                // 音が続くステップでも位相がつながるよう，曲の先頭からの時刻で位相を決める．
                const double time = static_cast<double>(s * song.tick + i) / song.rate;
                double v = 0.0;
                for (int h = 1; h <= harmonics; ++h) {
                    v += std::sin(2.0 * fx::kPi * freq * h * time) / h;
                }
                out[s * song.tick + i] +=
                    static_cast<float>(gains[c] * (step.level / 3.0) * std::exp(-1.0 * x) * v * 0.6);
            }
        }
    }
    return out;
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

struct Accuracy {
    double upper = 0.0;  // 上の 2 声が（組として）合っているステップの割合
    double bass = 0.0;   // 低音が合っている（休符どうし，または同じ音）ステップの割合
};

Accuracy accuracy(const Song& expected, const Song& got) {
    const std::size_t steps = expected.noise.size();
    REQUIRE(got.noise.size() == steps);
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

const Grid kGrid{static_cast<double>(kTick), 0.0};

// 食い違ったステップの一覧（失敗したときの手がかり）．「ステップ: 期待 -> 結果」．音程:音量，休符は "-"．
std::string mismatches(const Song& expected, const Song& got) {
    const auto text = [](const Step& step) {
        return step.level == 0 ? std::string("-") : std::to_string(step.note) + ":" + std::to_string(step.level);
    };
    std::string out;
    for (std::size_t s = 0; s < expected.noise.size(); ++s) {
        const Step e2 = expected.pitched[2][s];
        const Step g2 = got.pitched[2][s];
        const bool bass_ok = (e2.level == 0 && g2.level == 0) || (e2.level > 0 && g2.level > 0 && e2.note == g2.note);
        if (upper_notes(expected, s) == upper_notes(got, s) && bass_ok) {
            continue;
        }
        out += " | " + std::to_string(s) + ": ";
        for (std::size_t c = 0; c < 3; ++c) {
            out += text(expected.pitched[c][s]) + " ";
        }
        out += "-> ";
        for (std::size_t c = 0; c < 3; ++c) {
            out += text(got.pitched[c][s]) + " ";
        }
    }
    return out;
}

}  // namespace

TEST_CASE("TR1: 低音の単音（三角波）は Ch2 に正しい音程で入る") {
    for (int note = 0; note < kBassNoteCount; ++note) {
        CAPTURE(note);
        Song song = dfx::empty_song(6, kTick);
        for (auto& step : song.pitched[2]) {
            step = Step{static_cast<std::uint8_t>(note), 3};
        }

        const Song got = transcribe(render(song), 8000, kGrid);

        REQUIRE(got.noise.size() == 6);
        CHECK(got.tick == kTick);
        CHECK(got.rate == 8000);
        for (std::size_t s = 1; s < 5; ++s) {
            CHECK(got.pitched[2][s].level > 0);
            CHECK(got.pitched[2][s].note == note);
            CHECK(got.pitched[0][s].level == 0);
            CHECK(got.pitched[1][s].level == 0);
            CHECK(got.noise[s] == 0);
        }
    }
}

TEST_CASE("TR1: 上の声の単音（矩形波）は Ch0 に正しい音程で入る") {
    for (int note = kBassNoteCount; note < kNoteCount; ++note) {
        CAPTURE(note);
        Song song = dfx::empty_song(6, kTick);
        for (auto& step : song.pitched[0]) {
            step = Step{static_cast<std::uint8_t>(note), 3};
        }

        const Song got = transcribe(render(song), 8000, kGrid);

        for (std::size_t s = 1; s < 5; ++s) {
            CHECK(got.pitched[0][s].level > 0);
            CHECK(got.pitched[0][s].note == note);
            CHECK(got.pitched[1][s].level == 0);
            CHECK(got.pitched[2][s].level == 0);
        }
    }
}

TEST_CASE("TR1: 低音の音域にある矩形波（音 12〜19）は，低音として取られる") {
    for (int note = kUpperLowestNote; note < kBassNoteCount; ++note) {
        CAPTURE(note);
        Song song = dfx::empty_song(6, kTick);
        for (auto& step : song.pitched[0]) {
            step = Step{static_cast<std::uint8_t>(note), 3};
        }

        const Song got = transcribe(render(song), 8000, kGrid);

        for (std::size_t s = 1; s < 5; ++s) {
            CHECK(got.pitched[2][s].level > 0);
            CHECK(got.pitched[2][s].note == note);
        }
    }
}

TEST_CASE("TR2: 単旋律はそのまま Ch0 に入り，ほかのチャンネルは休符になる") {
    Song song = dfx::fixture_song(kTick);
    for (std::size_t s = 0; s < 64; ++s) {
        song.pitched[1][s] = Step{};
        song.pitched[2][s] = Step{};
        song.noise[s] = 0;
    }

    const Song got = transcribe(render(song), 8000, kGrid);

    const Accuracy a = accuracy(song, got);
    INFO("mismatches:" << mismatches(song, got));
    CHECK(a.upper >= 0.98);
    CHECK(a.bass >= 0.90);
    std::size_t noise_steps = 0;
    for (const std::uint8_t level : got.noise) {
        noise_steps += (level > 0) ? 1 : 0;
    }
    CHECK(noise_steps <= 6);  // 64 ステップの 10 % 以下
    MESSAGE("TR2: upper " << a.upper << ", bass " << a.bass << ", noise steps " << noise_steps);
}

TEST_CASE("TR3: 3 声 + ノイズの曲を採譜できる") {
    const Song song = dfx::fixture_song(kTick);

    const Song got = transcribe(render(song), 8000, kGrid);

    const Accuracy a = accuracy(song, got);
    INFO("mismatches:" << mismatches(song, got));
    CHECK(a.upper >= 0.95);
    CHECK(a.bass >= 0.90);
    CHECK(step_count(got) == 64);  // 返す楽譜はそのまま式にできる形（休符の音程は 0 など）
    // ノイズ：フィクスチャは 8 ステップの頭（音量 2）と真ん中（音量 3）で鳴る．
    std::size_t noise_found = 0;
    std::size_t noise_false = 0;
    for (std::size_t s = 0; s < 64; ++s) {
        if (got.noise[s] > 0) {
            (song.noise[s] > 0 ? noise_found : noise_false) += 1;
        }
    }
    CHECK(noise_found >= 8);  // 少なくとも大きいほう（8 個）は拾う
    CHECK(noise_false <= 3);
    MESSAGE("TR3: noise found " << noise_found << " / 16, false " << noise_false);
    MESSAGE("TR3: upper " << a.upper << ", bass " << a.bass);
}

TEST_CASE("TR8: 参照シンセの出力そのもの（折り返し雑音が多い）でも，大きくは崩れない") {
    const Song song = dfx::fixture_song(kTick);

    const Song got = transcribe(render_raw(song), 8000, kGrid);

    const Accuracy a = accuracy(song, got);
    INFO("mismatches:" << mismatches(song, got));
    // 3 声がそろっていれば，折り返した倍音が音として拾われる余地はほとんど無い（単旋律だけのときは拾われることがある）．
    CHECK(a.upper >= 0.95);
    CHECK(a.bass >= 0.85);
    MESSAGE("TR8: upper " << a.upper << ", bass " << a.bass);
}

TEST_CASE("TR4: 参照シンセと違う音色（倍音 1/h，+10 セント，減衰あり）でも採譜できる") {
    Song song = dfx::fixture_song(kTick);
    song.noise.assign(64, 0);

    const Song got = transcribe(render_additive(song, 10.0), 8000, kGrid);

    const Accuracy a = accuracy(song, got);
    INFO("mismatches:" << mismatches(song, got));
    CHECK(a.upper >= 0.90);
    CHECK(a.bass >= 0.85);
    MESSAGE("TR4: upper " << a.upper << ", bass " << a.bass);
}

TEST_CASE("TR5: 打楽器のような雑音の立ち上がりをノイズとして拾う") {
    Song song = dfx::fixture_song(kTick);
    song.noise.assign(64, 0);
    std::vector<float> audio = render(song);
    // 8 ステップごとに，1 ステップの前半だけ白色雑音（振幅 ±0.3）を足す．
    std::uint32_t state = 4242;
    std::set<std::size_t> hits;
    for (std::size_t s = 4; s < 64; s += 8) {
        hits.insert(s);
        for (std::size_t i = 0; i < kTick / 2; ++i) {
            state = state * 1664525u + 1013904223u;
            audio[s * kTick + i] += static_cast<float>((static_cast<double>(state >> 8) / 8388608.0 - 1.0) * 0.3);
        }
    }

    const Song got = transcribe(audio, 8000, kGrid);

    std::size_t found = 0;
    std::size_t false_hits = 0;
    for (std::size_t s = 0; s < 64; ++s) {
        if (got.noise[s] > 0) {
            (hits.count(s) != 0 ? found : false_hits) += 1;
        }
    }
    CHECK(found >= 7);       // 8 個のうち 80 % 以上
    CHECK(false_hits <= 6);  // 64 ステップの 10 % 以下
    MESSAGE("TR5: found " << found << " / 8, false " << false_hits);
}

TEST_CASE("TR6: 無音は全休符，ステップ 1 つ分に満たない入力は例外") {
    const std::vector<float> silence(64 * kTick, 0.0f);
    const Song got = transcribe(silence, 8000, kGrid);
    REQUIRE(got.noise.size() == 64);
    for (std::size_t s = 0; s < 64; ++s) {
        CHECK(got.pitched[0][s] == Step{});
        CHECK(got.pitched[1][s] == Step{});
        CHECK(got.pitched[2][s] == Step{});
        CHECK(got.noise[s] == 0);
    }

    const std::vector<float> tiny(kTick - 1, 0.1f);
    CHECK_THROWS_AS(transcribe(tiny, 8000, kGrid), std::runtime_error);
    CHECK_THROWS_AS(transcribe(silence, 8000, Grid{0.0, 0.0}), std::runtime_error);
    CHECK_THROWS_AS(transcribe(silence, 8000, Grid{std::nan(""), 0.0}), std::runtime_error);
    CHECK_THROWS_AS(transcribe(silence, 8000, Grid{1000.0, -1000.0}), std::runtime_error);
    CHECK_THROWS_AS(transcribe(silence, 100, kGrid), std::runtime_error);
}

TEST_CASE("TR9: ほとんどが無音の入力でも，鳴っている所は採譜される") {
    // 64 ステップのうち，先頭の 4 ステップだけ旋律が鳴る（鳴っているのは全体の 1 割未満）．
    Song song = dfx::empty_song(64, kTick);
    for (std::size_t s = 0; s < 4; ++s) {
        song.pitched[0][s] = Step{static_cast<std::uint8_t>(36 + s), 3};
    }

    const Song got = transcribe(render(song), 8000, kGrid);

    REQUIRE(got.noise.size() == 64);
    for (std::size_t s = 0; s < 4; ++s) {
        CAPTURE(s);
        CHECK(got.pitched[0][s].level > 0);
        CHECK(got.pitched[0][s].note == 36 + static_cast<int>(s));
    }
    for (std::size_t s = 5; s < 64; ++s) {
        CHECK(got.pitched[0][s].level == 0);
    }
}

TEST_CASE("TR10: 極端に短いステップ・少ないステップ数・両端のサンプルレートでも壊れない") {
    for (const std::uint32_t rate : {4000u, 8000u, 48000u}) {
        for (const double tick : {16.0, 17.5, 40.0}) {
            for (const std::size_t steps : {std::size_t{1}, std::size_t{2}, std::size_t{9}}) {
                CAPTURE(rate);
                CAPTURE(tick);
                CAPTURE(steps);
                const std::size_t n = static_cast<std::size_t>(tick * static_cast<double>(steps)) + 3;
                const std::vector<float> audio = fx::sine(440.0, 0.5, rate, n);

                const Song got = transcribe(audio, rate, Grid{tick, 0.0});

                CHECK(got.noise.size() == steps);
                CHECK(step_count(got) == steps);  // そのまま式にできる形
            }
        }
    }
}

TEST_CASE("TR7: 格子の位置（offset）と小数の tick に合わせて区切る") {
    const Song song = dfx::fixture_song(kTick);
    const std::vector<float> audio = render(song);
    const Song base = transcribe(audio, 8000, kGrid);

    // 先頭に 300 サンプルの無音を足し，末尾に半端な 500 サンプルを足す．
    std::vector<float> shifted(300, 0.0f);
    shifted.insert(shifted.end(), audio.begin(), audio.end());
    shifted.insert(shifted.end(), 500, 0.0f);

    const Song got = transcribe(shifted, 8000, Grid{1000.0, 300.0});

    REQUIRE(got.noise.size() == 64);
    const Accuracy a = accuracy(base, got);
    CHECK(a.upper == 1.0);
    CHECK(a.bass == 1.0);

    // offset が少し負（最初のステップが入力の少し手前から始まる）でも採譜できる．
    const Song early = transcribe(audio, 8000, Grid{1000.0, -40.0});
    REQUIRE(early.noise.size() == 64);
    CHECK(accuracy(base, early).upper >= 0.95);

    // tick が小数でも，楽譜の tick は整数に丸める．
    const Song fractional = transcribe(audio, 8000, Grid{999.6, 0.0});
    CHECK(fractional.tick == 1000);
    CHECK(fractional.noise.size() == 64);
    CHECK(accuracy(song, fractional).upper >= 0.9);
}
