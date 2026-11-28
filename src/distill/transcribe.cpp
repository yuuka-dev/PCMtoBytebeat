// SPDX-License-Identifier: GPL-3.0-or-later
#include "distill/transcribe.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

#include "distill/spectrum.hpp"

namespace w2b::distill {

namespace {

constexpr int kMaxHarmonics = 8;             // 音の強さに数える倍音の数
constexpr double kHarmonicDecay = 0.84;      // 倍音ごとの重み（h 番目は 0.84^(h-1)）
constexpr double kPitchTolerance = 0.015;    // 倍音を探す幅（±1.5 %．約 1/8 音）
constexpr double kFundamentalRatio = 0.25;   // 基音が，いちばん強い倍音のこの割合に満たない音は候補にしない
constexpr double kBassShare = 0.5;           // 低音：いちばん強い候補のこの割合以上で，いちばん低い音を取る
constexpr double kReferencePercentile = 0.9; // 音量の基準：曲全体の強さの 90 パーセンタイル
constexpr std::array<double, 3> kLevelSteps = {0.15, 0.4, 0.75};          // 基準に対する割合 → 音量 1 / 2 / 3
constexpr std::array<double, 3> kNoiseSteps = {0.3, 0.5, 0.75};           // ノイズ：大きい立ち上がりに対する割合
constexpr double kNoiseFloor = 0.004;        // ノイズの基準の下限（曲全体のエネルギーの基準に対する割合）
constexpr std::size_t kNoiseMedianSpan = 8;  // ノイズ：前後 8 ステップの中央値を「地の雑音」とみなす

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

// 鳴っているステップだけで見た p 分位点：最大値の floor_ratio 倍に満たない値（無音や，ごく小さい揺れ）は数えない．
// 曲の大半が無音でも，鳴っている所の大きさが基準になるようにするためのもの．すべて 0 なら 0．
double percentile(std::vector<double> values, double p);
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

// 値の列の p 分位点（0..1）．空なら 0．
double percentile(std::vector<double> values, double p) {
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t index = static_cast<std::size_t>(p * static_cast<double>(values.size() - 1));
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(index), values.end());
    return values[index];
}

std::uint8_t quantize_level(double ratio, const std::array<double, 3>& steps) {
    std::uint8_t level = 0;
    for (const double step : steps) {
        if (ratio >= step) {
            ++level;
        }
    }
    return level;
}

// 1 ステップ分の解析結果（音量を決める前）．
struct Pick {
    int note = 0;
    double strength = 0.0;
};

struct BassPick {
    Pick pick;
    Profile overtones{};  // 長い窓で測った「倍音 ÷ 基音」（別の音が重なっていれば大きめに出る）
};

struct Frame {
    Pick bass;
    std::array<Pick, 2> upper;  // 強い順
    double noise_energy = 0.0;  // 高域（サンプルレートの 1/4 以上）の雑音のエネルギーの見積もり
    double total_energy = 0.0;
};

// 低音：2 ステップ分の長い窓（周波数を細かく見る）で，低音の音域にあるスペクトルの山のうち，
// 十分に強くていちばん低いものを取る．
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
    BassPick result;
    for (std::size_t k = first; k <= last && strongest > 0.0; ++k) {
        if (!is_peak(k) || a[k] < kBassShare * strongest) {
            continue;
        }
        // 山の頂点を 3 点の放物線で補間し，いちばん近い音にする．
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
        result.pick = {nearest, a[k]};
        const double f = frequencies[static_cast<std::size_t>(nearest)];
        result.overtones[1] = 1.0;
        for (int h = 2; h <= kMaxHarmonics && f * h < 0.9 * nyquist; ++h) {
            result.overtones[static_cast<std::size_t>(h)] = peak(wide, f * h) / a[k];
        }
        break;
    }
    return result;
}

// 上の 2 声とノイズ：1 ステップ分の窓．上の声は，低音を引いてから強い音を取って引き，もう 1 音を取る．
Frame analyze_step(std::span<const float> audio, std::uint32_t rate, double center, std::size_t length,
                   std::size_t fft_size, const std::array<double, kNoteCount>& frequencies, const Pick& bass,
                   const Profile& bass_profile) {
    const double nyquist = rate / 2.0;
    Frame frame;
    frame.bass = bass;

    StepSpectrum narrow = step_spectrum(audio, rate, center, length, fft_size);
    for (const double a : narrow.amplitude) {
        frame.total_energy += a * a;
    }

    // ノイズ：高域（サンプルレートの 1/4 以上）のビンのパワーの中央値から，雑音のエネルギーを見積もる．
    // 音程のある音の倍音は一部のビンにしか立たないので，中央値にはほとんど効かない．
    // 白色雑音のパワーは指数分布に従い，中央値 = 平均 × ln 2．
    {
        const std::size_t first_high = static_cast<std::size_t>(std::ceil(nyquist / 2.0 / narrow.bin_hz));
        std::vector<double> power;
        for (std::size_t k = first_high; k < narrow.amplitude.size(); ++k) {
            power.push_back(narrow.amplitude[k] * narrow.amplitude[k]);
        }
        frame.noise_energy = percentile(power, 0.5) / std::log(2.0) * static_cast<double>(power.size());
    }
    if (bass.strength > 0.0) {
        // 低音を先に引く．引かないと，倍音の多い低音の 2 倍・3 倍の音が上の声として取られ，旋律が押し出される．
        // 引く量は長い窓で測った低音の強さから決める（短い窓のこの位置には，隣の音のすそが入っていることがある）．
        subtract_note(narrow, frequencies[static_cast<std::size_t>(bass.note)], nyquist, bass_profile, bass.strength);
    }
    const Profile unknown = sawtooth_profile();
    for (Pick& pick : frame.upper) {
        for (int note = kUpperLowestNote; note < kNoteCount; ++note) {
            const double s = salience(narrow, frequencies[static_cast<std::size_t>(note)], nyquist);
            if (s > pick.strength) {
                pick = {note, s};
            }
        }
        if (pick.strength > 0.0) {
            const double f = frequencies[static_cast<std::size_t>(pick.note)];
            subtract_note(narrow, f, nyquist, unknown, peak(narrow, f));
        }
    }
    return frame;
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

// 前後が同じ音で，真ん中だけオクターブ違う音は，前後に合わせる（オクターブの取り違えを直す）．
void fix_octave_slips(std::vector<Step>& track) {
    for (std::size_t s = 1; s + 1 < track.size(); ++s) {
        const Step before = track[s - 1];
        const Step after = track[s + 1];
        if (before.level == 0 || after.level == 0 || track[s].level == 0 || before.note != after.note) {
            continue;
        }
        const int difference = std::abs(static_cast<int>(track[s].note) - static_cast<int>(before.note));
        if (difference == 12 || difference == 24) {
            track[s].note = before.note;
        }
    }
}

}  // namespace

Song transcribe(std::span<const float> audio, std::uint32_t rate, const Grid& grid) {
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

    // ---- ステップごとの解析 ----
    const std::size_t length = static_cast<std::size_t>(std::llround(grid.tick));
    const std::size_t fft_size = fft_size_for(2 * length);
    const auto center_of = [&grid](std::size_t s) { return grid.offset + (static_cast<double>(s) + 0.5) * grid.tick; };
    std::vector<BassPick> bass(steps);
    for (std::size_t s = 0; s < steps; ++s) {
        bass[s] = pick_bass(audio, rate, center_of(s), length, fft_size, frequencies);
    }
    const Profile bass_profile = estimate_bass_profile(bass);
    std::vector<Frame> frames(steps);
    for (std::size_t s = 0; s < steps; ++s) {
        frames[s] = analyze_step(audio, rate, center_of(s), length, fft_size, frequencies, bass[s].pick, bass_profile);
    }

    // ---- 音量の基準：各ステップでいちばん強い音の，曲全体での 90 パーセンタイル ----
    std::vector<double> strongest(steps);
    std::vector<double> totals(steps);
    for (std::size_t s = 0; s < steps; ++s) {
        strongest[s] = std::max(frames[s].bass.strength, frames[s].upper[0].strength);
        totals[s] = frames[s].total_energy;
    }
    // 無音のステップは基準に数えない（数えると，曲の 9 割が無音のときに基準が 0 になり，全部が休符になる）．
    const double reference = sounding_percentile(strongest, kReferencePercentile, 0.05);
    const double total_reference = sounding_percentile(totals, kReferencePercentile, 0.0025);

    Song song;
    song.rate = rate;
    song.tick = static_cast<std::uint32_t>(length);
    for (auto& track : song.pitched) {
        track.assign(steps, Step{});
    }
    song.noise.assign(steps, 0);
    if (!(reference > 0.0)) {
        return song;  // 無音
    }

    const auto to_step = [reference](const Pick& pick) {
        const std::uint8_t level = quantize_level(pick.strength / reference, kLevelSteps);
        return (level == 0) ? Step{} : Step{static_cast<std::uint8_t>(pick.note), level};
    };
    for (std::size_t s = 0; s < steps; ++s) {
        song.pitched[2][s] = to_step(frames[s].bass);
        Step first = to_step(frames[s].upper[0]);
        Step second = to_step(frames[s].upper[1]);
        // 高いほうを Ch0，低いほうを Ch1．1 音だけなら Ch0．
        if (second.level > 0 && (first.level == 0 || second.note > first.note)) {
            std::swap(first, second);
        }
        song.pitched[0][s] = first;
        song.pitched[1][s] = second;
    }
    for (auto& track : song.pitched) {
        fix_octave_slips(track);
    }

    // ---- ノイズ：高域の雑音が「直前」と「前後の中央値」の両方を超えて増えたステップ ----
    // 音量は，曲の中の大きい立ち上がり（95 パーセンタイル，または最大の 1/4）に対する割合で決める．
    // 8000 Hz では打楽器の高域がほとんど残らず，曲全体のエネルギーに対する割合では小さすぎて拾えないため．
    // ただし基準には下限を置く（打楽器の無い曲で，わずかな揺れを音にしないため）．
    if (total_reference > 0.0) {
        std::vector<double> rises(steps, 0.0);
        double largest = 0.0;
        for (std::size_t s = 0; s < steps; ++s) {
            const std::size_t begin = (s >= kNoiseMedianSpan) ? s - kNoiseMedianSpan : 0;
            const std::size_t end = std::min(steps, s + kNoiseMedianSpan + 1);
            std::vector<double> around;
            around.reserve(end - begin);
            for (std::size_t k = begin; k < end; ++k) {
                around.push_back(frames[k].noise_energy);
            }
            const double floor_level = percentile(std::move(around), 0.5);
            const double previous = (s > 0) ? frames[s - 1].noise_energy : 0.0;
            rises[s] = std::max(0.0, frames[s].noise_energy - std::max(previous, floor_level));
            largest = std::max(largest, rises[s]);
        }
        const double noise_reference =
            std::max({percentile(rises, 0.95), 0.25 * largest, kNoiseFloor * total_reference});
        for (std::size_t s = 0; s < steps; ++s) {
            song.noise[s] = quantize_level(rises[s] / noise_reference, kNoiseSteps);
        }
    }
    return song;
}

}  // namespace w2b::distill
