// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/voices.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <utility>
#include <vector>

namespace w2b::distill {

namespace {

// 得点の単位は「基準に対する割合」（確かな音 1 つを 1 ステップ鳴らすと，おおよそ 0.3〜1.0）．
constexpr double kThreshold = 0.15;      // これより弱い候補は鳴らさない（音量 1 の境と同じ）．休符の得点でもある
constexpr double kStrengthCap = 2.0;     // 強さはここで頭を打つ（極端に強い 1 音が全体を決めないように）
constexpr double kVirtualOctave = 0.5;   // 候補の 1 オクターブ上・下として鳴らすときの，強さの見積もり
constexpr double kHeightBonus = 0.2;     // 旋律：真ん中より 2 オクターブ高いごとに，強さをこの割合だけ多く見積もる
constexpr double kLeadOffKey = 0.05;     // 調の外の音の損
constexpr double kHarmonyOffKey = 0.1;
constexpr double kClash = 0.4;           // 半音（短 2 度・長 7 度）でぶつかるときの損（弱いほうの音の強さに対する割合）
constexpr double kHarmonyAlone = 0.1;    // 伴奏だけが鳴るときの損（音の強さに対する割合．1 音だけなら旋律に入れる）

// 声部が音を移るときの損．
//   - 鳴らし始めと，音程の動き（距離に比例）：新しく鳴らす音の強さに対する割合（弱い音は少し，強い音は多く払う．
//     澄んだ曲の小さい音を，動いたというだけで消さないため）．
//   - 長 6 度（9 半音）を超える跳躍：音の強さによらない一定の損（弱い音を足がかりにして，別の流れに飛び移るのを防ぐ）．
// 分散和音や順次進行はそのまま通り，1〜2 ステップだけ離れた音域に飛ぶ並びは選ばれにくくなる．
struct MoveCost {
    double onset;  // 新しい音を鳴らし始める（強さに対する割合）
    double step;   // 1 オクターブぶん動く（強さに対する割合．距離に比例）
    double leap;   // 跳躍（一定．9 → 14 半音で 0 → この値）
};
constexpr MoveCost kLeadMove = {0.1, 0.2, 0.5};
constexpr MoveCost kHarmonyMove = {0.1, 0.2, 0.3};
constexpr MoveCost kBassMove = {0.1, 0.2, 0.1};
constexpr int kSmallInterval = 9;
constexpr int kFullLeap = 14;

// 低音：打楽器（バスドラムなど）の低い響きは，和音と関係なく同じ高さに出続ける．次の両方を満たす音は打楽器の響きとみなし，
// 旋律・伴奏に同じ音名が無いステップでは，強さを kBassStray 倍に見積もる（弱ければ鳴らさない）．
//   - 低音の第一候補が鳴っているステップの kPercussionDominance 以上を，その音が占める
//   - その音が第一候補のステップの kPercussionStray 以上で，前後の旋律・伴奏に同じ音名が無い
constexpr double kPercussionDominance = 0.3;
constexpr double kPercussionStray = 0.5;
constexpr double kBassStray = 0.5;
constexpr double kBassOffKey = 0.05;
constexpr std::size_t kChordSpan = 4;    // 低音：前後 4 ステップの旋律・伴奏を「和音」とみなす

constexpr int kNoMemory = -1;  // まだ 1 音も鳴らしていない
constexpr int kRestNote = -1;  // 選択肢「休符」

// あるステップで 1 つの声部が取れる選択肢．
struct Option {
    int note = kRestNote;    // kRestNote なら休符
    double strength = 0.0;   // 強さ（基準に対する割合）
    double score = 0.0;      // 得点（休符なら kThreshold：それに満たない得にしかならない音は，休むほうを選ぶ）
    int source = kRestNote;  // もとの候補の音（1 オクターブずらした選択肢では note と違う）
};

bool semitone_clash(int a, int b) {
    const int interval = ((a - b) % 12 + 12) % 12;
    return interval == 1 || interval == 11;
}

// 声部が，前の音（memory．休符をはさんでいてもよい）から，強さ strength の音 note に移るときの損．
double move_cost(int memory, bool was_on, int note, double strength, const MoveCost& cost) {
    if (memory == kNoMemory) {
        return cost.onset * strength;
    }
    if (memory == note) {
        return was_on ? 0.0 : cost.onset * strength;
    }
    const int distance = std::abs(note - memory);
    const double leap =
        cost.leap * std::clamp(distance - kSmallInterval, 0, kFullLeap - kSmallInterval) / (kFullLeap - kSmallInterval);
    return (cost.onset + cost.step * std::min(distance, 12) / 12.0) * strength + leap;
}

// 移るときの損の上限（強さが kStrengthCap のとき）．
constexpr double worst_move(const MoveCost& cost) {
    return (cost.onset + cost.step) * kStrengthCap + cost.leap;
}

// 旋律と伴奏の探索の状態：それぞれの「最後に鳴らした音」と「いま鳴っているか」．
struct Node {
    std::int8_t lead = kNoMemory;
    std::int8_t harmony = kNoMemory;
    bool lead_on = false;
    bool harmony_on = false;
    float lead_strength = 0.0f;     // このステップで鳴らした音の強さ（休符なら 0）
    float harmony_strength = 0.0f;
    std::uint32_t back = 0;         // 前のステップの状態の添字
    double score = 0.0;
};

constexpr std::size_t kVoiceStates = static_cast<std::size_t>(2 * (kNoteCount + 1));
constexpr std::size_t kStateCount = kVoiceStates * kVoiceStates;
constexpr std::uint32_t kNoIndex = std::numeric_limits<std::uint32_t>::max();

std::size_t state_key(const Node& node) {
    const std::size_t lead = static_cast<std::size_t>(node.lead + 1) * 2 + (node.lead_on ? 1 : 0);
    const std::size_t harmony = static_cast<std::size_t>(node.harmony + 1) * 2 + (node.harmony_on ? 1 : 0);
    return lead * kVoiceStates + harmony;
}

double median(std::vector<double> values, double fallback) {
    if (values.empty()) {
        return fallback;
    }
    const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

// 上の声の候補の「真ん中の高さ」（いちばん強い候補の音の中央値）．旋律の高さの得点の基準にする．
double middle_note(const Analysis& analysis) {
    std::vector<double> notes;
    for (const StepFeatures& step : analysis.steps) {
        if (step.upper[0].strength >= kThreshold * analysis.reference) {
            notes.push_back(step.upper[0].note);
        }
    }
    return median(std::move(notes), 36.0);
}

void pick_upper(const Analysis& analysis, const Key& key, Voices& voices) {
    const std::size_t steps = analysis.steps.size();
    const double reference = analysis.reference;
    const double middle = middle_note(analysis);

    std::vector<std::vector<Node>> history(steps);
    std::vector<Node> previous = {Node{}};
    std::vector<std::uint32_t> index(kStateCount, kNoIndex);
    std::vector<Option> lead_options;
    std::vector<Option> harmony_options;
    // 枝刈り：いちばん良い状態からこの幅より悪い状態は捨てる．状態の違いが効くのは，主に次に鳴らす音への移り方の損
    // （上限が worst_move）なので，ほぼ取りこぼさない．ただし「1 オクターブずらした選択肢」が使えるかどうかも
    // 直前の旋律の音で変わるので，厳密な最適ではなく近似になる．
    const double keep = worst_move(kLeadMove) + worst_move(kHarmonyMove) + 1e-9;

    for (std::size_t s = 0; s < steps; ++s) {
        lead_options.assign(1, Option{kRestNote, 0.0, kThreshold, kRestNote});
        harmony_options.assign(1, Option{kRestNote, 0.0, kThreshold, kRestNote});
        for (const Candidate& candidate : analysis.steps[s].upper) {
            const double ratio = std::min(kStrengthCap, candidate.strength / reference);
            if (ratio < kThreshold) {
                continue;
            }
            harmony_options.push_back(
                {candidate.note, ratio, ratio - (in_key(key, candidate.note) ? 0.0 : kHarmonyOffKey), candidate.note});
            for (const int shift : {0, 12, -12}) {
                const int note = candidate.note + shift;
                const double strength = (shift == 0) ? ratio : kVirtualOctave * ratio;
                if (note < kUpperLowestNote || note >= kNoteCount || strength < kThreshold) {
                    continue;
                }
                // 高さの上乗せは，真ん中より高い音にだけ付ける（低い音を割り引くと，低い 1 音が伴奏のほうへ寄ってしまう）．
                const double score = strength * (1.0 + kHeightBonus * std::max(0.0, note - middle) / 24.0) -
                                     (in_key(key, note) ? 0.0 : kLeadOffKey);
                // 同じ音の選択肢が重なったら，実際の候補を優先する（無ければ，ずらした選択肢のうち強いほう）．
                const auto same = std::find_if(lead_options.begin(), lead_options.end(),
                                               [note](const Option& o) { return o.note == note; });
                if (same == lead_options.end()) {
                    lead_options.push_back({note, strength, score, candidate.note});
                } else if (same->source != same->note && (shift == 0 || strength > same->strength)) {
                    *same = {note, strength, score, candidate.note};
                }
            }
        }

        std::vector<Node>& current = history[s];
        for (std::uint32_t p = 0; p < previous.size(); ++p) {
            const Node& from = previous[p];
            for (const Option& lead : lead_options) {
                const bool lead_on = lead.note != kRestNote;
                // 1 オクターブずらした選択肢は，直前の旋律の近く（長 6 度以内）に来るときだけ使える
                // （離れた音域に取れた音を，いまの旋律の音域に寄せるためのもの．何も無い所からは作らない）．
                if (lead_on && lead.source != lead.note &&
                    (from.lead == kNoMemory || std::abs(lead.note - from.lead) > kSmallInterval)) {
                    continue;
                }
                const double lead_cost =
                    lead_on ? move_cost(from.lead, from.lead_on, lead.note, lead.strength, kLeadMove) : 0.0;
                for (const Option& harmony : harmony_options) {
                    const bool harmony_on = harmony.note != kRestNote;
                    double total = from.score + lead.score + harmony.score - lead_cost;
                    if (harmony_on) {
                        if (lead_on) {
                            // 旋律は伴奏より高い．同じ候補を 2 つの声部で使わない．
                            if (lead.note <= harmony.note || lead.source == harmony.note) {
                                continue;
                            }
                            if (semitone_clash(lead.note, harmony.note)) {
                                total -= kClash * std::min(lead.strength, harmony.strength);
                            }
                        } else {
                            total -= harmony.strength * kHarmonyAlone;
                        }
                        total -= move_cost(from.harmony, from.harmony_on, harmony.note, harmony.strength, kHarmonyMove);
                    }
                    Node next;
                    next.lead = lead_on ? static_cast<std::int8_t>(lead.note) : from.lead;
                    next.harmony = harmony_on ? static_cast<std::int8_t>(harmony.note) : from.harmony;
                    next.lead_on = lead_on;
                    next.harmony_on = harmony_on;
                    next.lead_strength = lead_on ? static_cast<float>(lead.strength) : 0.0f;
                    next.harmony_strength = harmony_on ? static_cast<float>(harmony.strength) : 0.0f;
                    next.back = p;
                    next.score = total;
                    std::uint32_t& slot = index[state_key(next)];
                    if (slot == kNoIndex) {
                        slot = static_cast<std::uint32_t>(current.size());
                        current.push_back(next);
                    } else if (total > current[slot].score) {
                        current[slot] = next;
                    }
                }
            }
        }
        double best = -std::numeric_limits<double>::infinity();
        for (const Node& node : current) {
            index[state_key(node)] = kNoIndex;
            best = std::max(best, node.score);
        }
        std::erase_if(current, [best, keep](const Node& node) { return node.score < best - keep; });
        previous = current;
    }

    // いちばん良い終わりの状態から，さかのぼる．
    std::uint32_t at = 0;
    for (std::uint32_t i = 1; i < history[steps - 1].size(); ++i) {
        if (history[steps - 1][i].score > history[steps - 1][at].score) {
            at = i;
        }
    }
    for (std::size_t s = steps; s-- > 0;) {
        const Node& node = history[s][at];
        if (node.lead_on) {
            voices.lead[s] = {node.lead, node.lead_strength};
        }
        if (node.harmony_on) {
            voices.harmony[s] = {node.harmony, node.harmony_strength};
        }
        at = node.back;
    }
}

void pick_bass(const Analysis& analysis, const Key& key, Voices& voices) {
    const std::size_t steps = analysis.steps.size();
    const double reference = analysis.reference;

    // ステップごとの「旋律・伴奏で鳴っている音名」．
    std::vector<std::array<bool, 12>> sounding(steps);
    for (std::size_t s = 0; s < steps; ++s) {
        sounding[s].fill(false);
        for (const Candidate* upper : {&voices.lead[s], &voices.harmony[s]}) {
            if (upper->strength > 0.0) {
                sounding[s][static_cast<std::size_t>(upper->note % 12)] = true;
            }
        }
    }
    const auto in_chord = [&](std::size_t s, int note) {
        const std::size_t begin = (s >= kChordSpan) ? s - kChordSpan : 0;
        const std::size_t end = std::min(steps, s + kChordSpan + 1);
        for (std::size_t k = begin; k < end; ++k) {
            if (sounding[k][static_cast<std::size_t>(note % 12)]) {
                return true;
            }
        }
        return false;
    };

    // 打楽器の響きとみなす音を決める．
    std::array<std::size_t, kBassNoteCount> appearances{};
    std::array<std::size_t, kBassNoteCount> strays{};
    std::size_t total = 0;
    for (std::size_t s = 0; s < steps; ++s) {
        const Candidate& first = analysis.steps[s].basses[0];
        if (first.strength >= kThreshold * reference) {
            ++total;
            ++appearances[static_cast<std::size_t>(first.note)];
            strays[static_cast<std::size_t>(first.note)] += in_chord(s, first.note) ? 0 : 1;
        }
    }
    std::array<bool, kBassNoteCount> percussive{};
    for (std::size_t note = 0; note < percussive.size(); ++note) {
        const double count = static_cast<double>(appearances[note]);
        percussive[note] = appearances[note] > 0 && count >= kPercussionDominance * static_cast<double>(total) &&
                           static_cast<double>(strays[note]) >= kPercussionStray * count;
    }

    // 状態：最後に鳴らした音（kBassNoteCount 通り，または「まだ無い」）× いま鳴っているか．
    struct BassNode {
        double score = -std::numeric_limits<double>::infinity();
        std::uint32_t back = 0;
        float strength = 0.0f;
    };
    constexpr std::size_t kStates = static_cast<std::size_t>(kBassNoteCount + 1) * 2;
    const auto state_of = [](int memory, bool on) { return static_cast<std::size_t>(memory + 1) * 2 + (on ? 1 : 0); };
    std::vector<std::array<BassNode, kStates>> history(steps);
    std::array<BassNode, kStates> previous{};
    previous[state_of(kNoMemory, false)].score = 0.0;

    for (std::size_t s = 0; s < steps; ++s) {
        std::array<BassNode, kStates>& current = history[s];
        for (std::size_t p = 0; p < kStates; ++p) {
            if (!std::isfinite(previous[p].score)) {
                continue;
            }
            const int memory = static_cast<int>(p / 2) - 1;
            const bool was_on = (p % 2) == 1;
            const auto offer = [&](std::size_t state, double score, float strength) {
                if (score > current[state].score) {
                    current[state] = {score, static_cast<std::uint32_t>(p), strength};
                }
            };
            offer(state_of(memory, false), previous[p].score + kThreshold, 0.0f);
            for (const Candidate& candidate : analysis.steps[s].basses) {
                const double ratio = candidate.strength / reference;
                if (ratio < kThreshold) {
                    continue;
                }
                const bool stray = percussive[static_cast<std::size_t>(candidate.note)] && !in_chord(s, candidate.note);
                double gain = ratio * (stray ? kBassStray : 1.0);
                gain -= in_key(key, candidate.note) ? 0.0 : kBassOffKey;
                for (const Candidate* upper : {&voices.lead[s], &voices.harmony[s]}) {
                    if (upper->strength > 0.0 && semitone_clash(upper->note, candidate.note)) {
                        gain -= kClash * ratio;
                    }
                }
                const double cost = move_cost(memory, was_on, candidate.note, ratio, kBassMove);
                offer(state_of(candidate.note, true), previous[p].score + gain - cost, static_cast<float>(ratio));
            }
        }
        previous = current;
    }

    std::size_t at = 0;
    for (std::size_t i = 1; i < kStates; ++i) {
        if (history[steps - 1][i].score > history[steps - 1][at].score) {
            at = i;
        }
    }
    for (std::size_t s = steps; s-- > 0;) {
        const BassNode& node = history[s][at];
        if (at % 2 == 1) {
            voices.bass[s] = {static_cast<int>(at / 2) - 1, node.strength};
        }
        at = node.back;
    }
}

}  // namespace

Voices pick_voices(const Analysis& analysis, const Key& key) {
    const std::size_t steps = analysis.steps.size();
    Voices voices;
    voices.lead.assign(steps, Candidate{});
    voices.harmony.assign(steps, Candidate{});
    voices.bass.assign(steps, Candidate{});
    if (steps == 0 || !(analysis.reference > 0.0)) {
        return voices;
    }
    pick_upper(analysis, key, voices);
    pick_bass(analysis, key, voices);
    return voices;
}

}  // namespace w2b::distill
