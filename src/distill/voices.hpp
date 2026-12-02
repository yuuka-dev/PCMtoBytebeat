// SPDX-License-Identifier: GPL-3.0-or-later
// 声部の選び分け：ステップごとの音の候補から，旋律・伴奏・低音の 3 本の流れを取り出す．
//
// ステップごとに独立に「強い順」で選ぶと，旋律と伴奏がチャンネルの間を行き来し，確かでない音も同じ扱いで鳴る．
// ここでは曲全体を通して，「強い音を鳴らす得」と「音が飛ぶ・ぶつかる損」の合計がいちばん良くなる並びを選ぶ
// （動的計画法．状態は各声部の「最後に鳴らした音」と「いま鳴っているか」）．
#pragma once

#include <vector>

#include "distill/analysis.hpp"
#include "distill/key.hpp"

namespace w2b::distill {

// 3 本の流れ．長さはどれも analysis.steps と同じ．
// strength は音の強さ（基準 analysis.reference に対する割合）．0 なら休符．
struct Voices {
    std::vector<Candidate> lead;     // 旋律：上の声のうち高いほうの流れ．1 音しか鳴っていなければここに入る
    std::vector<Candidate> harmony;  // 伴奏：上の声のうち低いほうの流れ
    std::vector<Candidate> bass;     // 低音
};

// 声部を選ぶ．
//   - 旋律と伴奏は同時に決める（旋律は必ず伴奏より高い）．同じ音が続く並びを優先し，長 6 度を超える跳躍は損にする．
//     旋律が 1〜2 ステップ休む間に，伴奏の持続音へ飛び移ることはしない．
//   - 基準の 15 % に満たない候補は鳴らさない．
//   - 旋律は，候補の 1 オクターブ上・下の音としても鳴らせる．ただし直前の旋律の近く（長 6 度以内）に来るときだけ
//     （倍音からはオクターブを取り違えやすいので，離れた音域に取れた音を，いまの旋律の音域に寄せられるようにする．
//     強さは半分に見積もる）．
//   - 調の外の音，旋律と半音でぶつかる伴奏は損にする（強ければ鳴らす）．key.known が false なら調は見ない．
//   - 低音は，和音と関係なく同じ高さに出続ける響き（打楽器）を，旋律・伴奏に同じ音名が無いステップでは弱く見積もる．
// 無音（analysis.reference が 0）なら，すべて休符．
Voices pick_voices(const Analysis& analysis, const Key& key);

}  // namespace w2b::distill
