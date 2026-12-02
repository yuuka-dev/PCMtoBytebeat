// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/key.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace w2b::distill {

namespace {

using Profile = std::array<double, 12>;

// Krumhansl-Kessler の音名プロファイル（主音からの半音数ごとの「その調らしさ」）．
constexpr Profile kMajorProfile = {6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
constexpr Profile kMinorProfile = {6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17};

constexpr std::array<bool, 12> kMajorScale = {true, false, true, false, true, true, false, true, false, true, false, true};
// 自然的短音階（0 2 3 5 7 8 10）+ 導音（11）．
constexpr std::array<bool, 12> kMinorScale = {true, false, true, true, false, true, false, true, true, false, true, true};

// 分布 histogram と，主音を tonic に回したプロファイルとの相関係数．
double correlation(const Profile& histogram, const Profile& profile, int tonic) {
    double mean_h = 0.0;
    double mean_p = 0.0;
    for (std::size_t i = 0; i < 12; ++i) {
        mean_h += histogram[i] / 12.0;
        mean_p += profile[i] / 12.0;
    }
    double dot = 0.0;
    double hh = 0.0;
    double pp = 0.0;
    for (std::size_t i = 0; i < 12; ++i) {
        const double h = histogram[i] - mean_h;
        const double p = profile[(i + 12 - static_cast<std::size_t>(tonic)) % 12] - mean_p;
        dot += h * p;
        hh += h * h;
        pp += p * p;
    }
    return (hh > 0.0 && pp > 0.0) ? dot / std::sqrt(hh * pp) : 0.0;
}

}  // namespace

Key estimate_key(const Analysis& analysis) {
    Key key;
    if (!(analysis.reference > 0.0)) {
        return key;
    }
    // 音名ごとの重み：低音と，上の声の強い 2 つ．1 つの音が効きすぎないよう，基準の大きさで頭を打つ．
    Profile histogram{};
    double total = 0.0;
    const auto add = [&](const Candidate& c) {
        if (c.strength > 0.0) {
            const double weight = std::min(1.0, c.strength / analysis.reference);
            histogram[static_cast<std::size_t>(c.note % 12)] += weight;
            total += weight;
        }
    };
    for (const StepFeatures& step : analysis.steps) {
        add(step.bass);
        add(step.upper[0]);
        add(step.upper[1]);
    }
    if (!(total > 0.0)) {
        return key;
    }

    double best = -2.0;
    for (int tonic = 0; tonic < 12; ++tonic) {
        for (const bool minor : {false, true}) {
            const double c = correlation(histogram, minor ? kMinorProfile : kMajorProfile, tonic);
            if (c > best) {
                best = c;
                key = Key{tonic, minor, true, 0.0};
            }
        }
    }
    double inside = 0.0;
    for (int pitch = 0; pitch < 12; ++pitch) {
        inside += in_key(key, pitch) ? histogram[static_cast<std::size_t>(pitch)] : 0.0;
    }
    key.share = inside / total;
    key.known = key.share >= kMinKeyShare;
    return key;
}

bool in_key(const Key& key, int note) {
    if (!key.known) {
        return true;
    }
    const std::size_t degree = static_cast<std::size_t>(((note - key.tonic) % 12 + 12) % 12);
    return key.minor ? kMinorScale[degree] : kMajorScale[degree];
}

std::string key_name(const Key& key) {
    static constexpr std::array<const char*, 12> kNames = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    if (!key.known && !(key.share > 0.0)) {
        return "unknown";
    }
    const std::string name = std::string(kNames[static_cast<std::size_t>(key.tonic)]) + (key.minor ? " minor" : " major");
    return key.known ? name : "unknown (closest: " + name + ")";
}

ScoreStats score_stats(const Song& song, const Key& key) {
    const std::size_t steps = step_count(song);
    ScoreStats stats;
    std::size_t inside = 0;
    std::size_t clashing = 0;
    for (std::size_t s = 0; s < steps; ++s) {
        std::array<int, kPitchedChannels> sounding{};
        std::size_t count = 0;
        for (const auto& track : song.pitched) {
            if (track[s].level > 0) {
                sounding[count++] = track[s].note;
                ++stats.notes;
                inside += in_key(key, track[s].note) ? 1 : 0;
            }
        }
        if (count < 2) {
            continue;
        }
        ++stats.chords;
        bool clash = false;
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t j = i + 1; j < count; ++j) {
                const int interval = ((sounding[i] - sounding[j]) % 12 + 12) % 12;
                clash = clash || interval == 1 || interval == 11;
            }
        }
        clashing += clash ? 1 : 0;
    }
    if (stats.notes > 0) {
        stats.in_key = static_cast<double>(inside) / static_cast<double>(stats.notes);
    }
    if (stats.chords > 0) {
        stats.clashes = static_cast<double>(clashing) / static_cast<double>(stats.chords);
    }
    return stats;
}

}  // namespace w2b::distill
