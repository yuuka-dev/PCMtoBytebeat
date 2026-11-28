// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/pattern.hpp"

#include <array>
#include <optional>
#include <stdexcept>
#include <utility>

namespace w2b::distill {

namespace {

constexpr std::size_t kBlock = static_cast<std::size_t>(kPatternSteps);

using Block = std::array<std::uint8_t, kBlock>;

// トラックの block 番目のブロック（端数は 0 で埋める）．
Block block_at(const std::vector<std::uint8_t>& track, std::size_t block) {
    Block out{};
    for (std::size_t k = 0; k < kBlock; ++k) {
        const std::size_t i = block * kBlock + k;
        out[k] = (i < track.size()) ? track[i] : std::uint8_t{0};
    }
    return out;
}

int hamming(const Block& a, const Block& b) {
    int distance = 0;
    for (std::size_t k = 0; k < kBlock; ++k) {
        distance += (a[k] != b[k]) ? 1 : 0;
    }
    return distance;
}

// 決まった tolerance で 1 回まとめる．パターンが max_patterns を超えたら nullopt．
std::optional<PatternSet> compress_once(std::span<const std::vector<std::uint8_t>> tracks, int tolerance,
                                        std::size_t max_patterns) {
    const std::size_t steps = tracks.front().size();
    const std::size_t blocks = (steps + kBlock - 1) / kBlock;

    std::vector<Block> patterns;
    PatternSet set;
    set.tolerance = tolerance;
    std::vector<std::vector<std::size_t>> ids;  // トラックごとの，ブロックのパターン番号
    for (const auto& track : tracks) {
        std::vector<std::size_t> order;
        order.reserve(blocks);
        for (std::size_t b = 0; b < blocks; ++b) {
            const Block block = block_at(track, b);
            std::size_t best = patterns.size();
            int best_distance = tolerance + 1;
            for (std::size_t p = 0; p < patterns.size(); ++p) {
                const int distance = hamming(block, patterns[p]);
                if (distance < best_distance) {
                    best = p;
                    best_distance = distance;
                }
            }
            if (best == patterns.size()) {
                if (patterns.size() == max_patterns) {
                    return std::nullopt;
                }
                patterns.push_back(block);
            } else {
                // 変わったステップを数える（埋めた分は数えない）．
                for (std::size_t k = 0; k < kBlock && b * kBlock + k < steps; ++k) {
                    set.changed += (block[k] != patterns[best][k]) ? 1 : 0;
                }
            }
            order.push_back(best);
        }
        ids.push_back(std::move(order));
    }

    // パターン番号を文字にする．92 以下なら 1 文字，超えたら 92 進 2 桁．
    set.id_chars = (patterns.size() <= kMaxPatterns) ? 1 : 2;
    for (const auto& order : ids) {
        std::string text;
        text.reserve(order.size() * static_cast<std::size_t>(set.id_chars));
        for (const std::size_t id : order) {
            if (set.id_chars == 2) {
                text += static_cast<char>(kValueBase + static_cast<int>(id / kMaxPatterns));
            }
            text += static_cast<char>(kValueBase + static_cast<int>(id % kMaxPatterns));
        }
        set.orders.push_back(std::move(text));
    }

    set.patterns.reserve(patterns.size() * kBlock);
    for (const Block& pattern : patterns) {
        for (const std::uint8_t value : pattern) {
            set.patterns += static_cast<char>(kValueBase + value);
        }
    }
    return set;
}

}  // namespace

PatternSet compress_patterns(std::span<const std::vector<std::uint8_t>> tracks, int tolerance,
                             std::size_t max_patterns) {
    if (tracks.empty() || tracks.front().empty()) {
        throw std::invalid_argument("compress_patterns: there is nothing to compress");
    }
    for (const auto& track : tracks) {
        if (track.size() != tracks.front().size()) {
            throw std::invalid_argument("compress_patterns: the tracks have different lengths");
        }
        for (const std::uint8_t value : track) {
            if (value > kMaxPatternValue) {
                throw std::invalid_argument("compress_patterns: a value is too large for the table");
            }
        }
    }
    if (tolerance < 0 || tolerance > kPatternSteps) {
        throw std::invalid_argument("compress_patterns: tolerance must be between 0 and 8");
    }
    if (max_patterns < 1 || max_patterns > kMaxWidePatterns) {
        throw std::invalid_argument("compress_patterns: max_patterns must be between 1 and 8464");
    }

    // tolerance が 8 なら全ブロックが最初のパターンにまとまるので，必ず終わる．
    for (int t = tolerance; t <= kPatternSteps; ++t) {
        if (auto set = compress_once(tracks, t, max_patterns)) {
            return std::move(*set);
        }
    }
    throw std::logic_error("compress_patterns: unreachable");
}

std::vector<std::vector<std::uint8_t>> expand_patterns(const PatternSet& set, std::size_t steps) {
    if (set.patterns.size() % kBlock != 0) {
        throw std::invalid_argument("expand_patterns: the dictionary length is not a multiple of 8");
    }
    if (set.id_chars != 1 && set.id_chars != 2) {
        throw std::invalid_argument("expand_patterns: id_chars must be 1 or 2");
    }
    const std::size_t count = set.patterns.size() / kBlock;
    const std::size_t width = static_cast<std::size_t>(set.id_chars);

    std::vector<std::vector<std::uint8_t>> tracks;
    tracks.reserve(set.orders.size());
    for (const std::string& order : set.orders) {
        if (order.size() % width != 0 || steps > order.size() / width * kBlock) {
            throw std::invalid_argument("expand_patterns: steps is beyond the end of the order");
        }
        std::vector<std::uint8_t> track(steps);
        for (std::size_t i = 0; i < steps; ++i) {
            // パターン番号（1 文字，または 92 進 2 桁）．
            long long pattern = 0;
            for (std::size_t d = 0; d < width; ++d) {
                const int digit = static_cast<unsigned char>(order[i / kBlock * width + d]) - kValueBase;
                if (digit < 0 || digit >= static_cast<int>(kMaxPatterns)) {
                    throw std::invalid_argument("expand_patterns: the order contains an invalid character");
                }
                pattern = pattern * static_cast<long long>(kMaxPatterns) + digit;
            }
            if (static_cast<std::size_t>(pattern) >= count) {
                throw std::invalid_argument("expand_patterns: the order refers to a missing pattern");
            }
            const char ch = set.patterns[static_cast<std::size_t>(pattern) * kBlock + i % kBlock];
            const int value = static_cast<unsigned char>(ch) - kValueBase;
            if (value < 0 || value > kMaxPatternValue) {
                throw std::invalid_argument("expand_patterns: the dictionary contains an invalid character");
            }
            track[i] = static_cast<std::uint8_t>(value);
        }
        tracks.push_back(std::move(track));
    }
    return tracks;
}

}  // namespace w2b::distill
