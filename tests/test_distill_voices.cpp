// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <vector>

#include "distill/analysis.hpp"
#include "distill/key.hpp"
#include "distill/score.hpp"
#include "distill/voices.hpp"
#include "distill_fixtures.hpp"

using namespace w2b::distill;

namespace {

// 手で組んだ解析結果（基準 1.0．候補の strength がそのまま「基準に対する割合」になる）．
Analysis blank(std::size_t steps) {
    Analysis analysis;
    analysis.rate = 8000;
    analysis.tick = 1000;
    analysis.steps.resize(steps);
    analysis.reference = 1.0;
    analysis.total_reference = 1.0;
    return analysis;
}

void set_upper(Analysis& analysis, std::size_t step, std::initializer_list<Candidate> candidates) {
    std::size_t i = 0;
    for (const Candidate& c : candidates) {
        analysis.steps[step].upper[i++] = c;
    }
}

void set_bass(Analysis& analysis, std::size_t step, std::initializer_list<Candidate> candidates) {
    std::size_t i = 0;
    for (const Candidate& c : candidates) {
        analysis.steps[step].basses[i++] = c;
    }
    analysis.steps[step].bass = analysis.steps[step].basses[0];
}

const Key kNoKey{};  // 調は分からない（どの音も同じ扱い）

bool rests(const Candidate& c) {
    return !(c.strength > 0.0);
}

}  // namespace

TEST_CASE("K1: 調の推定：長音階だけの曲は，その長調になる") {
    // ト長調の音階（G A B C D E F#）を，主音と属音を長めにして並べる．
    const int scale[] = {7, 9, 11, 12, 14, 16, 18, 19};
    Analysis analysis = blank(64);
    for (std::size_t s = 0; s < 64; ++s) {
        const int degree = (s % 4 == 0) ? 0 : (s % 4 == 2) ? 4 : static_cast<int>(s % 8);
        set_upper(analysis, s, {{24 + scale[degree], 1.0}});
        set_bass(analysis, s, {{7, 0.8}});
    }

    const Key key = estimate_key(analysis);

    CHECK(key.known);
    CHECK(key.tonic == 7);
    CHECK_FALSE(key.minor);
    CHECK(key.share == doctest::Approx(1.0));
    CHECK(key_name(key) == "G major");
    CHECK(in_key(key, 7));
    CHECK(in_key(key, 18 + 24));  // F#
    CHECK_FALSE(in_key(key, 17));  // F
}

TEST_CASE("K2: 調の推定：無音と，半音階だけの曲は「分からない」") {
    const Key silent = estimate_key(blank(16));
    CHECK_FALSE(silent.known);
    CHECK(key_name(silent) == "unknown");
    CHECK(in_key(silent, 1));  // 分からないときは，どの音も調の中として扱う

    Analysis chromatic = blank(48);
    for (std::size_t s = 0; s < 48; ++s) {
        set_upper(chromatic, s, {{24 + static_cast<int>(s % 12), 1.0}});
    }
    const Key key = estimate_key(chromatic);
    CHECK_FALSE(key.known);
    CHECK(key.share < kMinKeyShare);
    CHECK(in_key(key, 1));
}

TEST_CASE("K3: 短調は自然的短音階 + 導音") {
    const Key a_minor{9, true, true, 1.0};
    for (const int inside : {9, 11, 0, 2, 4, 5, 7, 8}) {  // A B C D E F G G#
        CHECK(in_key(a_minor, inside + 24));
    }
    for (const int outside : {10, 1, 3, 6}) {
        CHECK_FALSE(in_key(a_minor, outside + 24));
    }
    CHECK(key_name(a_minor) == "A minor");
}

TEST_CASE("K4: 楽譜の濁りの目安：調の中の音の割合と，半音でぶつかるステップの割合") {
    Song song = dfx::empty_song(4, 1000);
    song.pitched[0][0] = Step{36, 3};  // C と E：ぶつからない
    song.pitched[1][0] = Step{28, 2};
    song.pitched[0][1] = Step{37, 3};  // C# と C：半音（長 7 度）
    song.pitched[1][1] = Step{24, 2};
    song.pitched[0][2] = Step{36, 3};  // B と C：半音（低音と）
    song.pitched[2][2] = Step{11, 2};
    song.pitched[0][3] = Step{36, 3};  // 1 音だけ

    const ScoreStats stats = score_stats(song, Key{0, false, true, 1.0});

    CHECK(stats.notes == 7);
    CHECK(stats.chords == 3);
    CHECK(stats.clashes == doctest::Approx(2.0 / 3.0));
    CHECK(stats.in_key == doctest::Approx(6.0 / 7.0));  // C# だけが外

    const ScoreStats empty = score_stats(dfx::empty_song(4, 1000), Key{});
    CHECK(empty.notes == 0);
    CHECK(std::isnan(empty.in_key));
    CHECK(std::isnan(empty.clashes));
}

TEST_CASE("V1: 2 音なら高いほうが旋律，低いほうが伴奏．1 音なら旋律") {
    Analysis analysis = blank(12);
    for (std::size_t s = 0; s < 8; ++s) {
        // 候補は強い順．低いほうが強くても，旋律は高いほう．
        set_upper(analysis, s, {{28, 0.9}, {40, 0.6}});
    }
    for (std::size_t s = 8; s < 12; ++s) {
        set_upper(analysis, s, {{30, 0.7}});
    }

    const Voices voices = pick_voices(analysis, kNoKey);

    REQUIRE(voices.lead.size() == 12);
    for (std::size_t s = 0; s < 8; ++s) {
        CAPTURE(s);
        CHECK(voices.lead[s].note == 40);
        CHECK(voices.lead[s].strength == doctest::Approx(0.6));
        CHECK(voices.harmony[s].note == 28);
        CHECK(voices.harmony[s].strength == doctest::Approx(0.9));
        CHECK(rests(voices.bass[s]));
    }
    for (std::size_t s = 8; s < 12; ++s) {
        CAPTURE(s);
        // 1 音だけになったら，伴奏（28 の続き）ではなく旋律に入る．
        CHECK(voices.lead[s].note == 30);
        CHECK(rests(voices.harmony[s]));
    }
}

TEST_CASE("V2: 旋律が休む間，旋律は伴奏の持続音に飛び移らない") {
    // 伴奏は音 21 を鳴らし続ける．旋律は音 38 付近で，1〜2 ステップの休みをはさむ．
    const int melody[] = {38, 38, 0, 41, 0, 0, 40, 38, 0, 36, 38, 0, 0, 41, 40, 38};
    Analysis analysis = blank(16);
    for (std::size_t s = 0; s < 16; ++s) {
        if (melody[s] != 0) {
            set_upper(analysis, s, {{21, 0.7}, {melody[s], 0.6}});
        } else {
            set_upper(analysis, s, {{21, 0.7}});
        }
    }

    const Voices voices = pick_voices(analysis, kNoKey);

    for (std::size_t s = 0; s < 16; ++s) {
        CAPTURE(s);
        CHECK(voices.harmony[s].note == 21);
        CHECK(voices.harmony[s].strength > 0.0);
        if (melody[s] != 0) {
            CHECK(voices.lead[s].note == melody[s]);
        } else {
            CHECK(rests(voices.lead[s]));
        }
    }
}

TEST_CASE("V3: 閾値に満たない候補と，流れから遠く離れた弱い候補は鳴らさない") {
    Analysis analysis = blank(12);
    for (std::size_t s = 0; s < 12; ++s) {
        set_upper(analysis, s, {{40, 0.8}, {28, 0.5}, {22, 0.1}});  // 3 つ目は閾値（0.15）未満
    }
    // ステップ 5 は旋律も伴奏も休みで，2 オクターブ近く上の弱い候補だけがある．
    analysis.steps[5].upper = {};
    set_upper(analysis, 5, {{59, 0.2}});

    const Voices voices = pick_voices(analysis, kNoKey);

    for (std::size_t s = 0; s < 12; ++s) {
        CAPTURE(s);
        if (s == 5) {
            CHECK(rests(voices.lead[s]));
            CHECK(rests(voices.harmony[s]));
        } else {
            CHECK(voices.lead[s].note == 40);
            CHECK(voices.harmony[s].note == 28);
        }
    }
}

TEST_CASE("V4: オクターブの取り違えは，前後の旋律に合わせる") {
    // 伴奏は音 21 を鳴らし続ける．旋律は音 40 だが，ステップ 4 だけ 1 オクターブ下の音として取れている．
    Analysis analysis = blank(8);
    for (std::size_t s = 0; s < 8; ++s) {
        set_upper(analysis, s, {{40, 0.8}, {21, 0.7}});
    }
    analysis.steps[4].upper = {};
    set_upper(analysis, 4, {{28, 0.8}, {21, 0.7}});

    const Voices voices = pick_voices(analysis, kNoKey);

    for (std::size_t s = 0; s < 8; ++s) {
        CAPTURE(s);
        CHECK(voices.lead[s].note == 40);
        CHECK(voices.lead[s].strength > 0.0);
        CHECK(voices.harmony[s].note == 21);
    }
    CHECK(voices.lead[4].strength < voices.lead[3].strength);  // ずらした音は弱めに見積もる
}

TEST_CASE("V5: 分散和音のような小さい動きは，弱い音でもそのまま通す") {
    // 伴奏が 2 ステップごとに 3〜4 半音動く．強さは 0.45 → 0.2（音量 2 → 1）のくり返し．
    const int chord[] = {21, 24, 28, 24};
    Analysis analysis = blank(32);
    for (std::size_t s = 0; s < 32; ++s) {
        set_upper(analysis, s, {{45, 0.9}, {chord[(s / 2) % 4], (s % 2 == 0) ? 0.45 : 0.2}});
    }

    const Voices voices = pick_voices(analysis, kNoKey);

    for (std::size_t s = 0; s < 32; ++s) {
        CAPTURE(s);
        CHECK(voices.lead[s].note == 45);
        CHECK(voices.harmony[s].note == chord[(s / 2) % 4]);
        CHECK(voices.harmony[s].strength > 0.0);
    }
}

TEST_CASE("V6: 無音・候補なしは全部が休符") {
    const Voices silent = pick_voices(blank(8), kNoKey);
    REQUIRE(silent.lead.size() == 8);
    for (std::size_t s = 0; s < 8; ++s) {
        CHECK(rests(silent.lead[s]));
        CHECK(rests(silent.harmony[s]));
        CHECK(rests(silent.bass[s]));
    }

    Analysis no_reference = blank(4);
    no_reference.reference = 0.0;
    const Voices none = pick_voices(no_reference, kNoKey);
    CHECK(none.lead.size() == 4);
    CHECK(rests(none.lead[0]));

    CHECK(pick_voices(blank(0), kNoKey).lead.empty());
}

TEST_CASE("V7: 低音：和音と関係なく出続ける低い響き（打楽器）は，和音に無いステップでは鳴らさない") {
    // 低音の第一候補はずっと音 0（C）．上の声は 30 ステップが D と A，残り 10 ステップが C と G．
    Analysis analysis = blank(40);
    for (std::size_t s = 0; s < 40; ++s) {
        if (s < 30) {
            set_upper(analysis, s, {{38, 0.8}, {33, 0.6}});      // D5, A4
            set_bass(analysis, s, {{0, 0.3}, {2, 0.2}});         // C2（響き），D2
        } else {
            set_upper(analysis, s, {{36, 0.8}, {31, 0.6}});      // C5, G4
            set_bass(analysis, s, {{0, 0.3}});
        }
    }

    const Voices voices = pick_voices(analysis, kNoKey);

    for (std::size_t s = 0; s < 26; ++s) {  // 和音が変わる直前（前後 4 ステップを見る）は問わない
        CAPTURE(s);
        CHECK(voices.bass[s].note == 2);  // 和音にある D を取る
        CHECK(voices.bass[s].strength > 0.0);
    }
    for (std::size_t s = 30; s < 40; ++s) {
        CAPTURE(s);
        CHECK(voices.bass[s].note == 0);
        CHECK(voices.bass[s].strength > 0.0);
    }
}

TEST_CASE("V8: 低音：動く低音は，上の声に同じ音名が無くても鳴らす") {
    // 低音は 4 ステップごとに音が変わる（どれも上の声には無い音名）．
    const int line[] = {4, 9, 11, 7, 5, 6};  // E A B G F F#
    Analysis analysis = blank(48);
    for (std::size_t s = 0; s < 48; ++s) {
        set_upper(analysis, s, {{38, 0.8}});  // D
        set_bass(analysis, s, {{line[(s / 4) % 6], 0.35}});
    }

    const Voices voices = pick_voices(analysis, kNoKey);

    for (std::size_t s = 0; s < 48; ++s) {
        CAPTURE(s);
        CHECK(voices.bass[s].note == line[(s / 4) % 6]);
        CHECK(voices.bass[s].strength == doctest::Approx(0.35));
    }
}

TEST_CASE("V9: 半音でぶつかる弱い伴奏は鳴らさない（強ければ鳴らす）") {
    Analysis weak = blank(8);
    Analysis strong = blank(8);
    for (std::size_t s = 0; s < 8; ++s) {
        set_upper(weak, s, {{40, 0.8}, {29, 0.2}});    // E と F（長 7 度）：伴奏が弱い
        set_upper(strong, s, {{40, 0.8}, {29, 0.7}});
    }

    const Voices a = pick_voices(weak, kNoKey);
    const Voices b = pick_voices(strong, kNoKey);

    for (std::size_t s = 0; s < 8; ++s) {
        CAPTURE(s);
        CHECK(a.lead[s].note == 40);
        CHECK(rests(a.harmony[s]));
        CHECK(b.lead[s].note == 40);
        CHECK(b.harmony[s].note == 29);
    }
}
