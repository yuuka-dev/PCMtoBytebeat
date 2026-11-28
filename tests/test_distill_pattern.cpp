// SPDX-License-Identifier: GPL-3.0-or-later
#include "doctest.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>

#include "distill/pattern.hpp"

using namespace w2b::distill;

namespace {

using Track = std::vector<std::uint8_t>;

const Track kBlockA = {1, 2, 3, 4, 5, 6, 7, 8};
const Track kBlockB = {9, 9, 0, 0, 9, 9, 0, 0};

Track join(std::initializer_list<Track> blocks) {
    Track out;
    for (const Track& block : blocks) {
        out.insert(out.end(), block.begin(), block.end());
    }
    return out;
}

// 文字 = 値 + 35．
std::string chars(const Track& values) {
    std::string out;
    for (const std::uint8_t v : values) {
        out += static_cast<char>(v + 35);
    }
    return out;
}

std::size_t differences(const std::vector<Track>& a, const std::vector<Track>& b) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        for (std::size_t k = 0; k < a[i].size(); ++k) {
            count += (a[i][k] != b[i][k]) ? 1 : 0;
        }
    }
    return count;
}

}  // namespace

TEST_CASE("PT1: 同じブロックは 1 つのパターンにまとまり，展開すると元に戻る") {
    const std::vector<Track> tracks = {join({kBlockA, kBlockB, kBlockA, kBlockA}),
                                       join({kBlockB, kBlockB, kBlockA, kBlockA})};

    const PatternSet set = compress_patterns(tracks, 0);

    CHECK(set.pattern_count() == 2);
    CHECK(set.patterns == chars(kBlockA) + chars(kBlockB));
    REQUIRE(set.orders.size() == 2);
    CHECK(set.orders[0] == "#$##");
    CHECK(set.orders[1] == "$$##");
    CHECK(set.tolerance == 0);
    CHECK(set.changed == 0);
    CHECK(expand_patterns(set, 32) == tracks);
}

TEST_CASE("PT2: 1 ステップだけ違うブロックは，許容誤差 1 でまとまる") {
    Track near_a = kBlockA;
    near_a[3] = 40;
    const std::vector<Track> tracks = {join({kBlockA, near_a})};

    const PatternSet exact = compress_patterns(tracks, 0);
    CHECK(exact.pattern_count() == 2);
    CHECK(exact.changed == 0);
    CHECK(expand_patterns(exact, 16) == tracks);

    const PatternSet merged = compress_patterns(tracks, 1);
    CHECK(merged.pattern_count() == 1);
    CHECK(merged.orders[0] == "##");
    CHECK(merged.tolerance == 1);
    CHECK(merged.changed == 1);
    CHECK(expand_patterns(merged, 16) == std::vector<Track>{join({kBlockA, kBlockA})});
}

TEST_CASE("PT2: いちばん近いパターンを選ぶ．同点なら先に登録されたもの") {
    Track far = kBlockA;  // A と 2 ステップ違う
    far[0] = 50;
    far[1] = 51;
    Track probe = far;    // far と 1 ステップ，A と 3 ステップ違う
    probe[2] = 52;
    Track tie = kBlockA;  // A と 1 ステップ，far と 1 ステップ違う
    tie[0] = 50;

    const PatternSet set = compress_patterns(std::vector<Track>{join({kBlockA, kBlockB, far, probe, tie})}, 1);

    // A，B，far の 3 パターン．probe は far に（距離 1），tie は先に登録された A に寄せる．
    CHECK(set.pattern_count() == 3);
    CHECK(set.orders[0] == "#$%%#");
    CHECK(set.changed == 2);
}

TEST_CASE("PT3: パターンが上限を超えたら，許容誤差を上げて収める") {
    // 100 種類のブロック（2 か所だけ違う）．
    Track track;
    for (int i = 0; i < 100; ++i) {
        Track block = kBlockA;
        block[0] = static_cast<std::uint8_t>(10 + i / 10);
        block[1] = static_cast<std::uint8_t>(10 + i % 10);
        track.insert(track.end(), block.begin(), block.end());
    }
    const std::vector<Track> tracks = {track};

    // 2 文字の番号を使えば，まとめずに全部入る．
    const PatternSet wide = compress_patterns(tracks, 0);
    CHECK(wide.pattern_count() == 100);
    CHECK(wide.id_chars == 2);
    CHECK(wide.tolerance == 0);
    CHECK(wide.changed == 0);
    REQUIRE(wide.orders.size() == 1);
    CHECK(wide.orders[0].size() == 200);
    CHECK(wide.orders[0].substr(0, 4) == "###$");        // パターン 0，1
    CHECK(wide.orders[0].substr(2 * 92, 2) == "$#");     // パターン 92 = 1 * 92 + 0
    CHECK(expand_patterns(wide, 800) == tracks);

    // 1 文字に収める指定なら，許容誤差を上げてまとめる．
    const PatternSet set = compress_patterns(tracks, 0, kMaxPatterns);

    CHECK(set.pattern_count() <= kMaxPatterns);
    CHECK(set.id_chars == 1);
    CHECK(set.tolerance >= 1);
    REQUIRE(set.orders.size() == 1);
    CHECK(set.orders[0].size() == 100);
    const auto expanded = expand_patterns(set, 800);
    CHECK(set.changed > 0);
    CHECK(set.changed == differences(expanded, tracks));

    // 上限を小さくしても収まる（いちばん強くまとめれば 1 パターンになる）．
    const PatternSet tiny = compress_patterns(tracks, 0, 1);
    CHECK(tiny.pattern_count() == 1);
    CHECK(tiny.changed == differences(expand_patterns(tiny, 800), tracks));
}

TEST_CASE("PT4: 端数のブロックは 0 で埋める") {
    const Track track = {5, 5, 5, 5, 5, 5, 5, 5, 7, 7, 7, 7, 7};  // 13 ステップ
    const std::vector<Track> tracks = {track};

    const PatternSet set = compress_patterns(tracks, 0);

    CHECK(set.pattern_count() == 2);
    CHECK(set.patterns == chars({5, 5, 5, 5, 5, 5, 5, 5}) + chars({7, 7, 7, 7, 7, 0, 0, 0}));
    CHECK(set.orders[0] == "#$");
    CHECK(expand_patterns(set, 13) == tracks);
    // 展開は並び順の長さ（16 ステップ）まで．
    CHECK(expand_patterns(set, 16)[0].size() == 16);
    CHECK_THROWS_AS(expand_patterns(set, 17), std::invalid_argument);
}

TEST_CASE("PT4: 不正な入力は例外") {
    const std::vector<Track> good = {kBlockA};
    CHECK_THROWS_AS(compress_patterns(std::vector<Track>{}, 0), std::invalid_argument);
    CHECK_THROWS_AS(compress_patterns(std::vector<Track>{Track{}}, 0), std::invalid_argument);
    CHECK_THROWS_AS(compress_patterns(std::vector<Track>{kBlockA, Track{1, 2}}, 0), std::invalid_argument);
    CHECK_THROWS_AS(compress_patterns(std::vector<Track>{Track{92}}, 0), std::invalid_argument);
    CHECK_THROWS_AS(compress_patterns(good, -1), std::invalid_argument);
    CHECK_THROWS_AS(compress_patterns(good, 9), std::invalid_argument);
    CHECK_THROWS_AS(compress_patterns(good, 0, 0), std::invalid_argument);
    CHECK_THROWS_AS(compress_patterns(good, 0, kMaxWidePatterns + 1), std::invalid_argument);
    // 値 91（文字コード 126）は入る．
    CHECK(compress_patterns(std::vector<Track>{Track{91}}, 0).patterns == "~#######");

    PatternSet broken = compress_patterns(good, 0);
    broken.orders[0] = "$";  // 辞書に無いパターン
    CHECK_THROWS_AS(expand_patterns(broken, 8), std::invalid_argument);
    broken.id_chars = 2;
    broken.orders[0] = "#";    // 2 文字の番号なのに 1 文字しか無い
    CHECK_THROWS_AS(expand_patterns(broken, 8), std::invalid_argument);
    broken.id_chars = 3;
    CHECK_THROWS_AS(expand_patterns(broken, 8), std::invalid_argument);
    broken.id_chars = 1;
    broken.patterns[2] = ' ';  // 値にならない文字（35 未満）
    CHECK_THROWS_AS(expand_patterns(broken, 8), std::invalid_argument);
    broken.patterns[2] = '#';
    broken.patterns.pop_back();  // 8 の倍数でない
    CHECK_THROWS_AS(expand_patterns(broken, 8), std::invalid_argument);
}
