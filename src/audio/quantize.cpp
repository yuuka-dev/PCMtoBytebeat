// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/quantize.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace w2b {

namespace {

struct Format {
    double scale;  // フルスケール（±1）が何 LSB か
    int mid;       // 無音のコード
    int max;       // 最大のコード
};

Format format_of(int bits) {
    if (bits == 6) {
        return {31.0, 32, 63};
    }
    if (bits == 8) {
        return {127.0, 128, 255};
    }
    throw std::invalid_argument("bits must be 6 or 8");
}

// splitmix64．std:: の乱数分布は処理系ごとに結果が違うので使わない
// （同じ入力からは，どの環境でも同じ式を出したい）．
class SplitMix64 {
public:
    explicit SplitMix64(std::uint64_t seed) : state_(seed) {}

    // [0, 1) の一様乱数．
    double uniform() {
        std::uint64_t z = (state_ += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
    }

private:
    std::uint64_t state_;
};

constexpr std::uint64_t kDitherSeed = 0x7761763262656174ULL;  // "wav2beat"

}  // namespace

std::vector<std::uint8_t> quantize(std::span<const float> in, int bits, Dither dither) {
    const Format f = format_of(bits);
    SplitMix64 rng(kDitherSeed);
    std::vector<std::uint8_t> out(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        // 乱数は入力の値に関係なく 1 サンプルにつき 2 個消費する（位置と結果の対応を固定する）．
        const double d = (dither == Dither::Tpdf) ? rng.uniform() - rng.uniform() : 0.0;
        if (std::isnan(in[i])) {
            out[i] = static_cast<std::uint8_t>(f.mid);
            continue;
        }
        // ±inf や極端な値で整数変換があふれないよう，先に範囲を絞る．
        const double x = std::clamp(static_cast<double>(in[i]), -4.0, 4.0);
        const int code = static_cast<int>(std::floor(x * f.scale + d + 0.5)) + f.mid;
        out[i] = static_cast<std::uint8_t>(std::clamp(code, 0, f.max));
    }
    return out;
}

float dequantize(std::uint8_t code, int bits) {
    const Format f = format_of(bits);
    return static_cast<float>((static_cast<int>(code) - f.mid) / f.scale);
}

std::uint8_t output_byte_of(std::uint8_t code, int bits) {
    if (bits == 6) {
        return static_cast<std::uint8_t>((code & 0x3F) << 2);
    }
    if (bits == 8) {
        return code;
    }
    throw std::invalid_argument("bits must be 6 or 8");
}

}  // namespace w2b
