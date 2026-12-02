// SPDX-License-Identifier: GPL-3.0-or-later
// 調（キー）の推定と，楽譜の「濁り」の目安．
#pragma once

#include <cstddef>
#include <limits>
#include <string>

#include "distill/analysis.hpp"
#include "distill/score.hpp"

namespace w2b::distill {

struct Key {
    int tonic = 0;       // 主音の音名（0 = C 〜 11 = B）
    bool minor = false;  // 短調なら true
    bool known = false;  // 推定できなかった（無音，または音階に収まらない音が多い）なら false
    double share = 0.0;  // 候補の重みのうち，推定した調の音階に入っている割合（0〜1）
};

// share がこれに満たないとき，調は「分からない」として扱う（転調や半音階の多い曲で，外れた調を押し付けないため）．
inline constexpr double kMinKeyShare = 0.8;

// 曲全体の音名の分布から調を推定する（Krumhansl-Kessler の音名プロファイルとの相関がいちばん高い調）．
// 転調は見ない（曲全体で 1 つ）．候補が無い（無音），または音階に入る重みが kMinKeyShare に満たなければ known が false
// （そのときも tonic・minor・share には，いちばん近かった調の値が入る）．
Key estimate_key(const Analysis& analysis);

// 音 note が調の音階に入っているか．長調は 7 音，短調は自然的短音階 + 導音（半音下の第 7 音）の 8 音．
// key.known が false なら，どの音も true．
bool in_key(const Key& key, int note);

// 表示用の名前（"D minor"，"C major"，"unknown"）．
std::string key_name(const Key& key);

// 楽譜の濁りの目安．
struct ScoreStats {
    std::size_t notes = 0;   // 鳴っている音の数（3 声の合計）
    std::size_t chords = 0;  // 2 声以上が同時に鳴っているステップの数
    double in_key = std::numeric_limits<double>::quiet_NaN();   // 調の音階に入っている音の割合（notes が 0 なら NaN）
    double clashes = std::numeric_limits<double>::quiet_NaN();  // 半音でぶつかる組があるステップの割合（chords が 0 なら NaN）
};

// 3 声について，調の中の音の割合と，同時に鳴る音が半音（短 2 度・長 7 度）でぶつかるステップの割合を数える．
ScoreStats score_stats(const Song& song, const Key& key);

}  // namespace w2b::distill
