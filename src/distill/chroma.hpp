// SPDX-License-Identifier: GPL-3.0-or-later
// クロマ一致率：元の音声と，楽譜を鳴らした音とで，ステップごとの「12 の音名の強さ」がどれだけ似ているか．
#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

#include "distill/score.hpp"
#include "distill/tempo.hpp"

namespace w2b::distill {

struct ChromaMatch {
    double score = std::numeric_limits<double>::quiet_NaN();  // 0〜1．比べるステップが無ければ NaN
    std::size_t steps = 0;                                    // 比べたステップ数
};

// source（モノラル，song.rate Hz）を grid で区切ったステップと，song を参照シンセで鳴らした音のステップを比べる．
//   - ステップごとに，65〜2000 Hz のパワーを 12 の音名に振り分けたベクトル（クロマ）を作り，コサイン類似度を取る．
//   - 一致率は，元の音声が無音でないステップ（いちばん大きいステップの -50 dB 以上）での平均．
//   - loop が true なら，楽譜は最後まで行ったら先頭に戻る．false なら楽譜の長さまでを比べる．
// オクターブの違いと音色の違いは区別しない．目安の数値で，高ければよい採譜とは限らない．
ChromaMatch chroma_match(std::span<const float> source, const Grid& grid, const Song& song, bool loop);

// 同じ比較を，すでに鳴らした音（rendered．ステップ k は k·tick から始まる）に対して行う．スタイルによらず使える．
// 比べるのは，source と rendered の両方にあるステップまで．
ChromaMatch chroma_match(std::span<const float> source, const Grid& grid, std::uint32_t rate,
                         std::span<const float> rendered, std::uint32_t tick);

}  // namespace w2b::distill
