// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/analysis.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

#include "distill/spectrum.hpp"

namespace w2b::distill {

namespace {

constexpr int kMaxHarmonics = 8;             // 音の強さに数える倍音の数
constexpr double kHarmonicDecay = 0.84;      // 倍音ごとの重み（h 番目は 0.84^(h-1)）
constexpr double kPitchTolerance = 0.015;    // 倍音を探す幅（±1.5 %．約 1/8 音）
constexpr double kFundamentalRatio = 0.25;   // 基音が，いちばん強い倍音のこの割合に満たない音は候補にしない
constexpr double kBassShare = 0.5;           // 低音：いちばん強い候補のこの割合以上で，いちばん低い音を取る
constexpr double kBassOtherShare = 0.25;     // 低音：ほかの候補として残す山（いちばん強い山に対する割合）
constexpr double kReferencePercentile = 0.9; // 音量の基準：曲全体の強さの 90 パーセンタイル
constexpr std::array<double, 3> kOnsetSteps = {0.3, 0.5, 0.75};  // 立ち上がり：大きい立ち上がりに対する割合
constexpr std::size_t kOnsetMedianSpan = 8;  // 立ち上がり：前後 8 ステップの中央値を「地の大きさ」とみなす
constexpr double kLowBandFrom = 30.0;        // 低域のエネルギーを測る範囲（Hz）
constexpr double kLowBandTo = 120.0;

// f の ±tolerance（少なくとも ±1 ビン）の範囲のビン番号．スペクトルの外なら空（first > last）．
struct BinRange {
    std::size_t first = 1;
    std::size_t last = 0;
};

BinRange bins_around(const StepSpectrum& spectrum, double frequency, double half_width_bins) {
    const double center = frequency / spectrum.bin_hz;
    const double last_bin = static_cast<double>(spectrum.amplitude.size() - 1);
    const double low = std::max(1.0, std::floor(center - half_width_bins));
    const double high = std::min(last_bin, std::ceil(center + half_width_bins));
    if (low > high) {
        return {};
    }
    return {static_cast<std::size_t>(low), static_cast<std::size_t>(high)};
}

// 周波数 frequency の成分の振幅（±1.5 % の範囲の最大値）．
double peak(const StepSpectrum& spectrum, double frequency) {
    const double half = std::max(1.0, kPitchTolerance * frequency / spectrum.bin_hz);
    const BinRange range = bins_around(spectrum, frequency, half);
    double best = 0.0;
    for (std::size_t k = range.first; k <= range.last; ++k) {
        best = std::max(best, spectrum.amplitude[k]);
    }
    return best;
}

int harmonic_count(double frequency, double nyquist) {
    return std::clamp(static_cast<int>(0.9 * nyquist / frequency), 1, kMaxHarmonics);
}

// 音の強さ：倍音の振幅の重み付き和．基音がほとんど無い（倍音だけが別の音と重なっている）候補は 0．
double salience(const StepSpectrum& spectrum, double frequency, double nyquist) {
    const int harmonics = harmonic_count(frequency, nyquist);
    const double fundamental = peak(spectrum, frequency);
    double sum = fundamental;
    double weight = kHarmonicDecay;
    double strongest_overtone = 0.0;
    for (int h = 2; h <= harmonics; ++h) {
        const double amplitude = peak(spectrum, frequency * h);
        sum += weight * amplitude;
        strongest_overtone = std::max(strongest_overtone, amplitude);
        weight *= kHarmonicDecay;
    }
    return (fundamental < kFundamentalRatio * strongest_overtone) ? 0.0 : sum;
}

// 倍音の強さの見込み：profile[h] は「h 番目の倍音の振幅 ÷ 基音の振幅」（h = 1..kMaxHarmonics）．
using Profile = std::array<double, kMaxHarmonics + 1>;

// 音色が分からないときの見込み：h 番目の倍音は基音の 1/h まで（矩形波・のこぎり波ならちょうど消える）．
Profile sawtooth_profile() {
    Profile profile{};
    for (int h = 1; h <= kMaxHarmonics; ++h) {
        profile[static_cast<std::size_t>(h)] = 1.0 / h;
    }
    return profile;
}

// 取った音をスペクトルから引く．h 番目の倍音は「fundamental（基音の振幅）× profile[h]」まで引く
// （kMaxHarmonics より上は 1/h で小さくなるとみなす）．倍音の位置に別の音が重なっていれば，その分は残る．
void subtract_note(StepSpectrum& spectrum, double frequency, double nyquist, const Profile& profile,
                   double fundamental) {
    if (!(fundamental > 0.0)) {
        return;
    }
    for (int h = 1; frequency * h < nyquist; ++h) {
        const double f = frequency * h;
        const double actual = peak(spectrum, f);
        if (!(actual > 0.0)) {
            continue;
        }
        const double ratio = (h <= kMaxHarmonics) ? profile[static_cast<std::size_t>(h)]
                                                  : profile[kMaxHarmonics] * kMaxHarmonics / h;
        const double remain = std::max(0.0, 1.0 - fundamental * ratio / actual);
        const double half = std::max(spectrum.lobe_bins, 2.0 * kPitchTolerance * f / spectrum.bin_hz);
        const BinRange range = bins_around(spectrum, f, half);
        for (std::size_t k = range.first; k <= range.last; ++k) {
            spectrum.amplitude[k] *= remain;
        }
    }
}

// 値の列の p 分位点（0..1）．空なら 0．
double percentile(std::vector<double> values, double p) {
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t index = static_cast<std::size_t>(p * static_cast<double>(values.size() - 1));
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index), values.end());
    return values[index];
}

// 鳴っているステップだけで見た p 分位点：最大値の floor_ratio 倍に満たない値（無音や，ごく小さい揺れ）は数えない．
// 曲の大半が無音でも，鳴っている所の大きさが基準になるようにするためのもの．すべて 0 なら 0．
double sounding_percentile(const std::vector<double>& values, double p, double floor_ratio) {
    double largest = 0.0;
    for (const double v : values) {
        largest = std::max(largest, v);
    }
    std::vector<double> sounding;
    for (const double v : values) {
        if (v > 0.0 && v >= floor_ratio * largest) {
            sounding.push_back(v);
        }
    }
    return percentile(std::move(sounding), p);
}

struct BassPick {
    Candidate pick;                                     // 第一候補（無ければ strength 0）
    std::array<Candidate, kBassCandidates> candidates;  // 先頭は pick．残りは，ほかの山を強い順に
    Profile overtones{};  // 長い窓で測った pick の「倍音 ÷ 基音」（別の音が重なっていれば大きめに出る）
};

// 低音：2 ステップ分の長い窓（周波数を細かく見る）で，低音の音域にあるスペクトルの山を見る．
// 第一候補は，十分に強くていちばん低い山．ほかの山（第一候補より弱くてもよい）も候補として残す．
// 倍音の和で比べると，上の声の音が「違う低音の倍音」に重なって取り違えるので，山の位置だけで決める．
BassPick pick_bass(std::span<const float> audio, std::uint32_t rate, double center, std::size_t length,
                   std::size_t fft_size, const std::array<double, kNoteCount>& frequencies) {
    const double nyquist = rate / 2.0;
    const StepSpectrum wide = step_spectrum(audio, rate, center, 2 * length, fft_size);
    const std::vector<double>& a = wide.amplitude;
    const double lowest = frequencies[0] * (1.0 - 2.0 * kPitchTolerance);
    const double highest = frequencies[kBassNoteCount - 1] * (1.0 + 2.0 * kPitchTolerance);
    const std::size_t first = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(lowest / wide.bin_hz)));
    const std::size_t last = std::min(a.size() - 2, static_cast<std::size_t>(std::floor(highest / wide.bin_hz)));
    const auto is_peak = [&a](std::size_t k) { return a[k] > a[k - 1] && a[k] >= a[k + 1]; };

    double strongest = 0.0;
    for (std::size_t k = first; k <= last; ++k) {
        if (is_peak(k)) {
            strongest = std::max(strongest, a[k]);
        }
    }
    // 山の頂点を 3 点の放物線で補間し，いちばん近い音にする．
    const auto note_at = [&](std::size_t k) {
        const double curve = a[k - 1] - 2.0 * a[k] + a[k + 1];
        const double shift = (curve < 0.0) ? 0.5 * (a[k - 1] - a[k + 1]) / curve : 0.0;
        const double frequency = (static_cast<double>(k) + shift) * wide.bin_hz;
        int nearest = 0;
        for (int note = 1; note < kBassNoteCount; ++note) {
            if (std::abs(std::log(frequency / frequencies[static_cast<std::size_t>(note)])) <
                std::abs(std::log(frequency / frequencies[static_cast<std::size_t>(nearest)]))) {
                nearest = note;
            }
        }
        return nearest;
    };

    BassPick result;
    if (!(strongest > 0.0)) {
        return result;
    }
    // 第一候補：十分に強い山のうち，いちばん低いもの．
    std::size_t picked = 0;
    for (std::size_t k = first; k <= last; ++k) {
        if (is_peak(k) && a[k] >= kBassShare * strongest) {
            picked = k;
            break;
        }
    }
    result.pick = {note_at(picked), a[picked]};
    result.candidates[0] = result.pick;
    const double f = frequencies[static_cast<std::size_t>(result.pick.note)];
    result.overtones[1] = 1.0;
    for (int h = 2; h <= kMaxHarmonics && f * h < 0.9 * nyquist; ++h) {
        result.overtones[static_cast<std::size_t>(h)] = peak(wide, f * h) / a[picked];
    }

    // ほかの候補：第一候補と違う音の山を，強い順に．
    std::vector<Candidate> others;
    for (std::size_t k = first; k <= last; ++k) {
        if (k == picked || !is_peak(k) || a[k] < kBassOtherShare * strongest) {
            continue;
        }
        const int note = note_at(k);
        if (note == result.pick.note) {
            continue;
        }
        const auto same = std::find_if(others.begin(), others.end(),
                                       [note](const Candidate& c) { return c.note == note; });
        if (same == others.end()) {
            others.push_back({note, a[k]});
        } else {
            same->strength = std::max(same->strength, a[k]);
        }
    }
    std::stable_sort(others.begin(), others.end(),
                     [](const Candidate& x, const Candidate& y) { return x.strength > y.strength; });
    for (std::size_t i = 0; i < others.size() && i + 1 < result.candidates.size(); ++i) {
        result.candidates[i + 1] = others[i];
    }
    return result;
}

// 上の声の候補と，雑音・低域のエネルギー：1 ステップ分の窓．
// 上の声は，低音を引いてから「強い音を取って引く」を kUpperCandidates 回くり返す．
StepFeatures analyze_step(std::span<const float> audio, std::uint32_t rate, double center, std::size_t length,
                          std::size_t fft_size, const std::array<double, kNoteCount>& frequencies,
                          const BassPick& bass_pick, const Profile& bass_profile) {
    const double nyquist = rate / 2.0;
    const Candidate& bass = bass_pick.pick;
    StepFeatures features;
    features.bass = bass;
    features.basses = bass_pick.candidates;

    StepSpectrum narrow = step_spectrum(audio, rate, center, length, fft_size);
    for (const double a : narrow.amplitude) {
        features.total_energy += a * a;
    }
    {
        const auto bin_of = [&narrow](double hz) { return static_cast<std::size_t>(hz / narrow.bin_hz); };
        const std::size_t first = std::max<std::size_t>(1, bin_of(kLowBandFrom) + 1);
        const std::size_t last = std::min(narrow.amplitude.size() - 1, bin_of(kLowBandTo));
        for (std::size_t k = first; k <= last; ++k) {
            features.low_energy += narrow.amplitude[k] * narrow.amplitude[k];
        }
    }

    // 雑音：高域（サンプルレートの 1/4 以上）のビンのパワーの中央値から，雑音のエネルギーを見積もる．
    // 音程のある音の倍音は一部のビンにしか立たないので，中央値にはほとんど効かない．
    // 白色雑音のパワーは指数分布に従い，中央値 = 平均 × ln 2．
    {
        const std::size_t first_high = static_cast<std::size_t>(std::ceil(nyquist / 2.0 / narrow.bin_hz));
        std::vector<double> power;
        for (std::size_t k = first_high; k < narrow.amplitude.size(); ++k) {
            power.push_back(narrow.amplitude[k] * narrow.amplitude[k]);
        }
        features.noise_energy = percentile(power, 0.5) / std::log(2.0) * static_cast<double>(power.size());
    }
    if (bass.strength > 0.0) {
        // 低音を先に引く．引かないと，倍音の多い低音の 2 倍・3 倍の音が上の声として取られ，旋律が押し出される．
        // 引く量は長い窓で測った低音の強さから決める（短い窓のこの位置には，隣の音のすそが入っていることがある）．
        subtract_note(narrow, frequencies[static_cast<std::size_t>(bass.note)], nyquist, bass_profile, bass.strength);
    }
    const Profile unknown = sawtooth_profile();
    for (Candidate& pick : features.upper) {
        for (int note = kUpperLowestNote; note < kNoteCount; ++note) {
            const double s = salience(narrow, frequencies[static_cast<std::size_t>(note)], nyquist);
            if (s > pick.strength) {
                pick = {note, s};
            }
        }
        if (!(pick.strength > 0.0)) {
            break;
        }
        const double f = frequencies[static_cast<std::size_t>(pick.note)];
        subtract_note(narrow, f, nyquist, unknown, peak(narrow, f));
    }
    return features;
}

// 低音の音色（倍音の強さ）を曲全体から見積もる．
// ステップごとの「倍音 ÷ 基音」は，その倍音の位置で別の音が鳴っていると大きく出る．
// 低音の音色が曲の中で変わらないとみなし，小さいほう（25 パーセンタイル）を低音そのものの倍音とする．
// 低音がはっきり鳴っているステップが少なければ，1/h の見込みを使う．
Profile estimate_bass_profile(const std::vector<BassPick>& picks) {
    std::vector<double> strengths;
    for (const BassPick& pick : picks) {
        strengths.push_back(pick.pick.strength);
    }
    const double loud = 0.3 * percentile(strengths, kReferencePercentile);
    Profile profile = sawtooth_profile();
    std::array<std::vector<double>, kMaxHarmonics + 1> ratios;
    for (const BassPick& pick : picks) {
        if (pick.pick.strength > 0.0 && pick.pick.strength >= loud) {
            for (std::size_t h = 2; h <= kMaxHarmonics; ++h) {
                ratios[h].push_back(pick.overtones[h]);
            }
        }
    }
    if (ratios[2].size() >= 4) {
        for (std::size_t h = 2; h <= kMaxHarmonics; ++h) {
            profile[h] = std::min(1.0, percentile(ratios[h], 0.25));
        }
    }
    return profile;
}

}  // namespace

std::uint8_t quantize_level(double ratio, const std::array<double, 3>& steps) {
    std::uint8_t level = 0;
    for (const double step : steps) {
        if (ratio >= step) {
            ++level;
        }
    }
    return level;
}

Analysis analyze(std::span<const float> audio, std::uint32_t rate, const Grid& grid) {
    if (rate < kMinRate || rate > kMaxRate) {
        throw std::runtime_error("the sample rate must be between 4000 and 48000 Hz");
    }
    if (!(grid.tick >= 16.0) || !std::isfinite(grid.tick) || !(grid.offset > -grid.tick) ||
        !std::isfinite(grid.offset)) {
        throw std::runtime_error("the step grid is invalid (a step must be at least 16 samples long)");
    }
    const double available = static_cast<double>(audio.size()) - grid.offset;
    if (available < grid.tick) {
        throw std::runtime_error("the input is shorter than one step");
    }
    const std::size_t steps = static_cast<std::size_t>(available / grid.tick);

    const Tuning tuning = make_tuning(rate);
    std::array<double, kNoteCount> frequencies{};
    for (int note = 0; note < kNoteCount; ++note) {
        frequencies[static_cast<std::size_t>(note)] = note_frequency(tuning, rate, note);
    }

    const std::size_t length = static_cast<std::size_t>(std::llround(grid.tick));
    const std::size_t fft_size = fft_size_for(2 * length);
    const auto center_of = [&grid](std::size_t s) { return grid.offset + (static_cast<double>(s) + 0.5) * grid.tick; };
    std::vector<BassPick> bass(steps);
    for (std::size_t s = 0; s < steps; ++s) {
        bass[s] = pick_bass(audio, rate, center_of(s), length, fft_size, frequencies);
    }
    const Profile bass_profile = estimate_bass_profile(bass);

    Analysis analysis;
    analysis.rate = rate;
    analysis.tick = static_cast<std::uint32_t>(length);
    analysis.steps.resize(steps);
    for (std::size_t s = 0; s < steps; ++s) {
        analysis.steps[s] =
            analyze_step(audio, rate, center_of(s), length, fft_size, frequencies, bass[s], bass_profile);
    }

    // 音量の基準：各ステップでいちばん強い音の，曲全体での 90 パーセンタイル．
    // 無音のステップは基準に数えない（数えると，曲の 9 割が無音のときに基準が 0 になり，全部が休符になる）．
    std::vector<double> strongest(steps);
    std::vector<double> totals(steps);
    for (std::size_t s = 0; s < steps; ++s) {
        strongest[s] = std::max(analysis.steps[s].bass.strength, analysis.steps[s].upper[0].strength);
        totals[s] = analysis.steps[s].total_energy;
    }
    analysis.reference = sounding_percentile(strongest, kReferencePercentile, 0.05);
    analysis.total_reference = sounding_percentile(totals, kReferencePercentile, 0.0025);
    return analysis;
}

Analysis first_steps(const Analysis& analysis, std::size_t steps) {
    if (steps == 0 || steps > analysis.steps.size()) {
        throw std::invalid_argument("first_steps: steps is out of range");
    }
    Analysis out = analysis;
    out.steps.resize(steps);
    return out;
}

std::vector<double> onset_strengths(std::span<const double> energy, double floor) {
    const std::size_t steps = energy.size();
    std::vector<double> rises(steps, 0.0);
    double largest = 0.0;
    for (std::size_t s = 0; s < steps; ++s) {
        const std::size_t begin = (s >= kOnsetMedianSpan) ? s - kOnsetMedianSpan : 0;
        const std::size_t end = std::min(steps, s + kOnsetMedianSpan + 1);
        const double floor_level = percentile(std::vector<double>(energy.begin() + static_cast<std::ptrdiff_t>(begin),
                                                                  energy.begin() + static_cast<std::ptrdiff_t>(end)),
                                              0.5);
        const double previous = (s > 0) ? energy[s - 1] : 0.0;
        rises[s] = std::max(0.0, energy[s] - std::max(previous, floor_level));
        largest = std::max(largest, rises[s]);
    }
    const double reference = std::max({percentile(rises, 0.95), 0.25 * largest, floor});
    if (!(reference > 0.0)) {
        return std::vector<double>(steps, 0.0);
    }
    for (double& rise : rises) {
        rise /= reference;
    }
    return rises;
}

std::vector<std::uint8_t> onset_levels(std::span<const double> energy, double floor) {
    const std::vector<double> strengths = onset_strengths(energy, floor);
    std::vector<std::uint8_t> levels(strengths.size(), 0);
    for (std::size_t s = 0; s < strengths.size(); ++s) {
        levels[s] = quantize_level(strengths[s], kOnsetSteps);
    }
    return levels;
}

}  // namespace w2b::distill
