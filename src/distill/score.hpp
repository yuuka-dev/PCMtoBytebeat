// SPDX-License-Identifier: GPL-3.0-or-later
// distill の楽譜（3 声 + ノイズ）と，それを鳴らす参照シンセ．
//
// 参照シンセは「式が鳴らすはずの音」を C++ で素直に書いたもの．
// distill/synth が作る IR は，全 t でこの出力と一致しなければならない．
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace w2b::distill {

inline constexpr int kNoteCount = 60;        // 音程 0 = C2（約 65.4 Hz）〜 59 = B6
inline constexpr int kLevelCount = 4;        // 音量 0（無音）〜 3
inline constexpr int kPatternSteps = 8;      // パターン 1 つのステップ数
inline constexpr int kPitchedChannels = 3;   // 0: 高音（矩形波），1: 中音（矩形波），2: 低音（三角波）

// テーブルの文字 = 値 + kValueBase（'#' から．空白と `"` を避ける）．
inline constexpr int kValueBase = 35;

// ミキサーの定数．合計の振幅は 3×12 + 3×9 + 3×15 + 3×6 = 126 で，出力は 2〜254 に収まる．
inline constexpr int kSquareGain0 = 12;
inline constexpr int kSquareGain1 = 9;
inline constexpr int kNoiseGain = 6;
inline constexpr int kTriangleAmplitude = 15;  // 三角波テーブルの値は -15〜15
inline constexpr int kWaveSize = 64;           // 三角波テーブルの点数
inline constexpr int kWaveBias = 50;           // 三角波テーブルの文字 = 値 + kWaveBias

// ノイズ：乱数テーブルの各文字（値 0〜63）から 1 ビットずつ引く．周期は 128 × 6 = 768 サンプル．
inline constexpr int kNoiseChars = 128;
inline constexpr int kNoiseBitsPerChar = 6;
inline constexpr int kNoisePeriod = kNoiseChars * kNoiseBitsPerChar;

inline constexpr std::uint32_t kMinRate = 4000;
inline constexpr std::uint32_t kMaxRate = 48000;

struct Step {
    std::uint8_t note = 0;   // 0..59．level が 0 のときは 0 にそろえる
    std::uint8_t level = 0;  // 0..3

    friend bool operator==(const Step&, const Step&) = default;
};

struct Song {
    std::uint32_t rate = 8000;
    std::uint32_t tick = 0;                                     // 1 ステップのサンプル数
    std::array<std::vector<Step>, kPitchedChannels> pitched;    // 長さはすべて同じ
    std::vector<std::uint8_t> noise;                            // ノイズの音量 0..3．長さは pitched と同じ
};

// 音程テーブル．位相は 1 周期 = 2^cycle_bits で，音 n の増分は increments[n % 12] << (n / 12)．
struct Tuning {
    int cycle_bits = 0;
    std::array<std::uint8_t, 12> increments{};  // 34〜126（そのまま印字可能 ASCII になる）
};

// rate に合わせた音程テーブル．rate が kMinRate〜kMaxRate の外なら std::invalid_argument．
Tuning make_tuning(std::uint32_t rate);

// 音 note が実際に鳴る周波数（Hz）．テーブルの丸めのぶん，平均律から少しずれる．
double note_frequency(const Tuning& tuning, std::uint32_t rate, int note);

// 平均律（A4 = 440 Hz）での音 note の周波数．
double equal_temperament_frequency(int note);

// 三角波テーブル（kWaveSize 文字）とノイズの乱数テーブル（kNoiseChars 文字）．内容は固定．
std::string triangle_table();
std::string noise_table();

// 時刻 t のノイズのビット（0 か 1）．
int noise_bit(std::uint64_t t);

// 楽譜の検査．壊れていれば std::invalid_argument．問題なければステップ数を返す．
//   rate の範囲，tick >= 1，4 トラックの長さが同じで 1 以上，note < 60，level < 4，
//   level が 0 のステップの note は 0，tick × ステップ数 < 2^31．
std::size_t step_count(const Song& song);

// 参照シンセ．楽譜を保持しない（song は ReferenceSynth より長く生きていること）．
class ReferenceSynth {
public:
    explicit ReferenceSynth(const Song& song);
    ReferenceSynth(Song&&) = delete;  // 一時オブジェクトへの参照を持たせない

    // 時刻 t の出力バイト．loop が false なら，最後のステップの後は 128．
    std::uint8_t byte(std::uint64_t t, bool loop) const;

    std::uint64_t total_samples() const { return total_; }

private:
    const Song& song_;
    Tuning tuning_;
    std::string wave_;
    std::uint64_t total_ = 0;  // tick × ステップ数
};

// ReferenceSynth を 1 回だけ使う場合の近道．
std::uint8_t synth_byte(const Song& song, std::uint64_t t, bool loop);

// t = 0..count-1 の出力を (バイト - 128) / 128 の float にしたもの．
std::vector<float> synth_audio(const Song& song, bool loop, std::uint64_t count);

}  // namespace w2b::distill
