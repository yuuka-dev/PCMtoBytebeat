# Phase 3 実装計画：`distill`

> **For agentic workers:** superpowers:executing-plans でセッション内に実装する（タスクごとのサブエージェントなし．PR ごとにレビューを 1 回）．
> 各タスクは「テストを書く → 失敗を確認 → 実装 → 全テスト通過 → コミット」．
> 状態：2026-11-28 承認済み（決定事項は既定案のとおり）．Phase 3 を `notes` から `distill` に置き換えることは決定済み．

- **Goal**：音声ファイルを採譜して，「音程パターンの辞書 + 4ch シンセ」の短い Bytebeat 式（目安 3〜8 KB）を出す．
- **Architecture**：`音声 → デコード・リサンプル（既存）→ テンポ推定 → ステップごとのスペクトル（自前 FFT）→ 楽譜（3 声 + ノイズ）→ パターン辞書 → IR（既存のノードだけ）→ emit（既存）`．
- **Tech Stack**：Phase 2 までと同じ（C++20 / CMake / dr_libs / doctest）．依存の追加なし（D3）．
- **Spec**：`CLAUDE.md`（「設計上の決めごと」），要求文の整理は `docs/plan-phase2.md` §8．

**これは「短いが近似の式」．** 元の音色・細部は再現しない．実曲でどこまで「それっぽく」なるかは，やってみないと分からない（§7 の 1）．

---

## 0. 決めること（既定案つき．違う所だけ言ってほしい）

| # | 論点 | 既定案 | 選ばなかった案 |
|---|---|---|---|
| D1 | コマンドの形 | **`wav2beat distill <input> -o <out.txt>`**（独立したサブコマンド） | `encode --mode distill`（`--bits` など table 専用のオプションと混ざる） |
| D2 | 出力の形 | **Bytebeat モードの式 1 本**．`-o` と `--dialect js\|c` で出す（`encode` と同じ） | 要求文の `--out-js`（自己完結 JS）と `--out-cpp`（`winmm` で再生する C++ ファイル）．前者は Funcbeat 相当で対象外，後者は別の出力形式で CI（Ubuntu）で確認できない |
| D3 | FFT | **自前の基数 2 FFT**（`audio/fft`．約 60 行．依存なし） | PocketFFT（BSD-3-Clause，シングルヘッダ，約 3500 行）／KISS FFT（BSD-3-Clause，`.c` + `.h` で「シングルヘッダのみ」に合わない）．ライセンスは記憶によるもので，入れるなら現行のものを確認する |
| D4 | 入力 | **音声ファイルだけ**（WAV / MP3 / FLAC）．式ファイルは `render` で WAV にしてから渡す | 式ファイルも直接読む（元の音源があるなら，6bit の式より元の音源のほうが採譜に向く） |
| D5 | テンポ | **`--bpm` を省略したら自動推定**（結果を stderr に出す．外れたら `--bpm` で上書き） | `--bpm` 必須 |
| D6 | 繰り返しの検出 | **`--detect-loop` を付けたときだけ**，楽譜の上で周期を探して 1 周分だけ式にする | 要求文どおり既定で有効・波形の MAE で探す（§5.2 に理由） |
| D7 | ディレイ | **入れない**（TODO）．状態を持てないので，式のシンセ部分を 2 回書くことになり倍の長さになる | 入れる |
| D8 | IR のノード | **増やさない**．`&` は `%`，三角波は波形テーブルで代用する | `& \| ^` を足す（パーサ・評価器・emit も変える） |
| D9 | 帯域の分け方 | **低音は帯域で 1 音，上は強い順に 2 音**を取り，高いほうを Ch0・低いほうを Ch1 にする | 要求文どおり固定の 3 帯域（主旋律が帯域をまたぐと別チャンネルに飛ぶ） |
| D10 | 実装の区切り | **PR を 3 本に分ける**（§6）．1 本ごとに報告して止まる | 1 本の PR にまとめる |

補足：

- **D2**：c 方言は `main(t){for(;;t++)putchar(式);}` に貼れる式のまま．c 方言は同じ文字列リテラルを参照の回数だけ書くので，js より長くなる（3〜8 KB の目安は js）．
- **D8**：出す式のシフトは「値が 0 以上・2^31 未満，シフト量 0〜12」に収まる．`docs/TODO.md` の「c 方言のシフトと JS の差」は Phase 4 の前まで持ち越せる．
- **D10**：1 本目（楽譜 → 式）は採譜なしでテストできる．2 本目（音声 → 楽譜）が研究寄りで，精度が読めない部分はここに閉じ込める．

## 1. 未指定なので解釈した点

| 項目 | 解釈 |
|---|---|
| 1 ステップの長さ | 16 分音符（1 拍 = 4 ステップ）．採譜は小数のサンプル数で刻み，式は整数に丸めた `N` サンプルで鳴らす（ずれは最大 0.05 %．聴いて分かる差ではない） |
| テンポが揺れる曲 | 対象外（一定のテンポだけ）．3 連符・スウィングも対象外 |
| 音域 | 60 音：0 = C2（65.4 Hz）〜 59 = B6（1969 Hz）．低音チャンネルは 0〜23，上の 2 声は 12〜59 |
| 音量 | ステップごとに 4 段階（0 = 無音）．ステップ内の減衰は付けない |
| Ch3 | ノイズ（打楽器）だけ．要求文の「装飾アルペジオ」は TODO |
| パターン番号 | 1 文字（辞書 1 つにつき最大 92 パターン）．超えたら許容誤差を自動で上げてまとめ，変えたステップ数を表示する |
| レポートの出力先 | stderr（成果物以外は stderr という決まりに合わせる） |
| 変換前後のサイズ比較 | 「式のバイト数」と「同じ区間を table 方式（6bit）にした場合の概算」を並べる |
| `--rate` | 4000〜48000．8000 以外では音程テーブルの刻みが粗くなる（最大誤差を stderr に出す） |
| `--loop` | `encode` と同じ意味（式が最後まで行ったら先頭に戻る）．`--detect-loop` で周期が見つかったら自動で有効 |
| 実曲での確認 | 手元でだけ行う．数値だけを `docs/TODO.md` の観測メモに書く（曲名・式・音はリポジトリに入れない） |

## 2. ファイルごとの責務

```
src/audio/fft.*            基数 2 の FFT，ハン窓をかけた振幅スペクトル                    （D3）
src/distill/score.*        楽譜（Song）の型，音程テーブル，参照シンセ（楽譜 → 出力バイト）
src/distill/pattern.*      8 ステップ単位のパターン辞書化と展開
src/distill/synth.*        楽譜 → ir::Program．IR と参照シンセの照合
src/distill/tempo.*        テンポとステップの位置の推定
src/distill/transcribe.*   音声 → 楽譜
src/distill/chroma.*       クロマ一致率
src/distill/loop.*         楽譜の繰り返し周期の検出
src/cli/args.*             DistillOptions を追加
src/cli/commands.*         run_distill を追加（各モジュールをつなぐだけ）
tests/test_fft.cpp test_distill_score.cpp test_distill_synth.cpp
tests/test_distill_transcribe.cpp test_distill_cli.cpp      新規
```

インターフェース（`fft` は名前空間 `w2b`，ほかは `w2b::distill`）：

```cpp
// audio/fft.hpp
void fft(std::span<std::complex<double>> data);          // 長さが 2 のべきでなければ std::invalid_argument
std::vector<double> magnitude_spectrum(std::span<const float> frame, std::size_t fft_size);
                                                          // ハン窓 → 0 詰め → |X[k]|（k = 0..fft_size/2）

// distill/score.hpp
inline constexpr int kNoteCount = 60;
inline constexpr int kPatternSteps = 8;
struct Step { std::uint8_t note = 0; std::uint8_t level = 0; };   // level 0 のとき note は 0 にそろえる
struct Song {
    std::uint32_t rate = 8000;
    std::uint32_t tick = 0;                              // 1 ステップのサンプル数（整数）
    std::array<std::vector<Step>, 3> pitched;            // 0: 高音，1: 中音，2: 低音．長さは同じ
    std::vector<std::uint8_t> noise;                     // 音量 0..3
};
struct Tuning { int cycle_bits; std::array<std::uint8_t, 12> increments; };
Tuning make_tuning(std::uint32_t rate);                  // 8000 Hz → cycle_bits 13，{67,71,75,80,84,89,95,100,106,113,119,126}
double note_frequency(const Tuning& tuning, std::uint32_t rate, int note);   // 実際に鳴る周波数
std::uint8_t synth_byte(const Song& song, std::uint64_t t, bool loop);       // 参照シンセ（§3 の式を素直に書いたもの）
std::vector<float> synth_audio(const Song& song, bool loop, std::uint64_t count);   // (バイト - 128) / 128

// distill/pattern.hpp
struct PatternSet {
    std::string patterns;                 // 8 文字 × パターン数
    std::vector<std::string> orders;      // トラックごと．1 文字 = パターン番号
    int tolerance = 0;                    // 実際に使った許容誤差
    std::size_t changed = 0;              // まとめたことで値が変わったステップ数
};
PatternSet compress_patterns(std::span<const std::vector<std::uint8_t>> tracks, int tolerance,
                             std::size_t max_patterns = 92);
std::vector<std::vector<std::uint8_t>> expand_patterns(const PatternSet& set, std::size_t steps);

// distill/synth.hpp
struct Distilled { ir::Program program; Song song; PatternSet notes[3]; PatternSet levels; };
                                                          // song は辞書化した後の（実際に鳴る）楽譜
Distilled build_synth_program(const Song& song, int tolerance, bool loop);
std::optional<std::uint64_t> first_mismatch(const ir::Program& program, const Song& song, bool loop);

// distill/tempo.hpp
struct Grid { double tick = 0.0; double offset = 0.0; };  // サンプル単位．ステップ k は offset + k·tick から
struct Tempo { double bpm = 0.0; Grid grid; bool estimated = false; };
Tempo estimate_tempo(std::span<const float> audio, std::uint32_t rate, std::optional<double> bpm);

// distill/transcribe.hpp
Song transcribe(std::span<const float> audio, std::uint32_t rate, const Grid& grid);

// distill/chroma.hpp
struct ChromaMatch { double score = 0.0; std::size_t steps = 0; };   // score は 0..1．比べるステップが無ければ NaN
ChromaMatch chroma_match(std::span<const float> source, const Grid& grid, const Song& song, bool loop);

// distill/loop.hpp
struct LoopPoint { std::size_t steps = 0; double mismatch = 0.0; };
std::optional<LoopPoint> find_loop(const Song& song);
```

CLI：

```
wav2beat distill <input> -o <out.txt> [--rate 8000] [--dialect js|c] [--start 秒] [--duration 秒]
                 [--bpm 数値] [--loop] [--detect-loop] [--tolerance 0..8]
```

stderr の出力例：

```
mode: distill, dialect: js, loop: off
sample rate: 8000 Hz, tempo: 128.00 BPM (estimated; use --bpm to override), tick: 938 samples, steps: 1664
patterns: notes 61 / 58 / 40, levels 37 (tolerance 0, changed 0 steps)
expression: 5123 bytes (table mode at 6 bits would be about 1560000 bytes)
verify: ok (IR output matches the synthesized score for every t)
chroma match: 71.3 % (1650 steps)
time: 2.1 s
note: this is an approximation; tuning error is at most 8 cents
```

## 3. 式の形（シンセ）

記号：`N` = 1 ステップのサンプル数，`L` = 全ステップ数，`K` = `cycle_bits`（8000 Hz では 13）．

```
τ    = t                （1 回再生）  /  t%(N·L)   （--loop）
s    = (τ/N|0)          ステップ番号
b    = (τ/(8N)|0)       ブロック番号
n_c  = DN_c[(ON_c[b]-35)*8 + s%8] - 35        音程（c = 0,1,2）
e_c  = DE[(OE_c[b]-35)*8 + s%8] - 35          音量（c = 0..3）
φ_c  = t%2^K * F[n_c%12] << (n_c/12|0)        位相（1 周期 = 2^K）
out  = 128
     + ((φ_0>>(K-1))%2*2-1) * e_0 * 12        Ch0 矩形波   ±36
     + ((φ_1>>(K-1))%2*2-1) * e_1 * 9         Ch1 矩形波   ±27
     + (W[(φ_2>>(K-6))%64]-50) * e_2          Ch2 三角波   ±45
     + (noise*2-1) * e_3 * 6                  Ch3 ノイズ   ±18
1 回再生：t<N·L ? out : 128
```

- 振幅の合計は最大 ±126 なので，出力は 2〜254 に収まる（折り返さない）．無音は 128（table 方式と同じ）．
- テーブル（どれも IR の `tables`．エスケープは emit が行う）：
  - `F`：12 音の位相増分．8000 Hz では `"CGKPTY_djqw~"`（67〜126）．平均律からのずれは最大 8 セント．
  - `W`：64 点の三角波（値 -15〜15 に 50 を足した文字）．
  - `DN_c`・`ON_c`：チャンネルごとの音程パターン辞書と並び順（文字 = 値 + 35）．
  - `DE`・`OE_c`：音量パターン辞書（4 チャンネル共通）と並び順．
- `t%2^K` を先に取るので，位相の計算は 2^26 未満に収まる（JS でも C の `int` でも同じ値）．`t` が大きくなっても波形は切れない（`2^K·c ≡ 0 (mod 2^K)`）．
- 式の固定部分は約 1 KB（見積もり）．195 秒・1664 ステップなら，並び順 1456 文字 + 辞書（最大 92 × 8 文字 × 4）で，全体は最大でも約 5.5 KB．
- **ノイズの式**は，次の候補を上から順に試し，基準を最初に満たしたものを使う（テスト SY5 が基準そのもの）．
  1. `u*u%8191*u%8191%2`（`u = t%8191`）
  2. `x*x%8191%2`（`x = u*u%8191`）
  3. 固定シードの乱数 128 文字のテーブルから 1 ビットずつ引く（周期 768 サンプル．必ず基準を満たす）
  - 基準：1 周期のビットの平均が 0.5 ± 0.05．256 サンプルの窓（128 ずつずらす）すべてで，スペクトル平坦度（パワーの幾何平均 ÷ 算術平均．白色雑音は約 0.56）が 0.3 以上．
  - 1 と 2 は多項式なので，短い区間だけ音程のある音（チャープ）になる恐れがある．それを数値ではじく．
  - **結果（PR 1）：3 を採用．** 1 と 2 は，`u` が 0 付近と周期の真ん中付近の窓で平坦度が 0.23〜0.30 に落ちた（ほかの窓は 0.48 以上）．式は `(R[(t%768/6|0)]-35>>t%6)%2`．

## 4. 採譜の方法（音声 → 楽譜）

**テンポ（`estimate_tempo`）**

1. オンセット強度：FFT 512 点・128 サンプルずらしで振幅スペクトルを取り，前のフレームから増えた分の合計．
2. `--bpm` が無ければ，オンセット強度の自己相関を 70〜180 BPM の範囲で調べ，拍・2 拍・4 拍の位置の和が最大のテンポを選ぶ．その後，全区間で「ステップの位置のオンセット強度の和」が最大になるよう ±2 % の範囲を 0.01 BPM 刻みで詰める．
3. ステップの位置（`offset`．0 以上 1 ステップ未満）も同じ和が最大になる所にする．`offset` より前の音（1 ステップ未満）は捨てる．
4. 倍・半分のテンポを選ぶことがある．stderr に出した値が違っていたら `--bpm` で上書きする．

**ステップごとの解析（`transcribe`）**

1. フレーム：ステップの中央に，長さ 1 ステップ分（上の声・ノイズ用）と 2 ステップ分（低音用）のハン窓を置く．FFT は「低音用の窓の 4 倍以上」の 2 のべき（8000 Hz・128 BPM なら 8192 点）．
2. 音 `m` の強さ：`S(m) = Σ_h 0.84^(h-1) · A(h·f_m)`．`f_m` はシンセが実際に鳴らす周波数，`A(f)` は `f` の ±3 %（1/4 音）以内の最大振幅，`h` は 1 から最大 8（ナイキストの 0.9 倍まで）．
3. 低音（Ch2）：長い窓のスペクトルで，音 0〜23 のうち `S` が最大の音．
4. 上の 2 声：短い窓のスペクトルから低音の倍音（±3 %）を消し，音 12〜59 で `S` が最大の音を取る → その倍音を消してもう 1 音．高いほうを Ch0，低いほうを Ch1（D9）．
5. 音量：選んだ音の `S` を，チャンネルごとの 90 パーセンタイルで割り，0.15 / 0.4 / 0.75 を境に 0〜3 にする（0 は休符）．
6. ノイズ（Ch3）：3 音の倍音を消した残りのうち 2 kHz 以上のエネルギー．前のステップから増えた分を 90 パーセンタイルで割り，同じ境で 0〜3 にする（鳴るのは立ち上がりのステップだけ）．
7. 後処理：前後が同じ音で 1 ステップだけ違う音は，前後に合わせる．

**限界（事実と見込み）**

- 低音：2 ステップ分の窓でも主ローブの幅は約 17 Hz で，C2 付近の半音（約 4 Hz）は基音だけでは分けられない．倍音の位置で分けるので，倍音の弱い低音（サイン波に近い音）は外しやすい（見込み）．
- 4 声以上の和音，ビブラート，残響，打楽器が重なった箇所は外しやすい（見込み）．

## 5. そのほかの部品

### 5.1 パターン辞書（`compress_patterns`）

- 各トラックを 8 ステップのブロックに切る（端数は 0 で埋める）．
- 先頭から順に，既存のパターンとのハミング距離（違うステップの数）が `tolerance` 以下で最小のものがあればそれを使い，無ければ追加する．
- パターンが 92 を超えたら `tolerance` を 1 上げてやり直す．使った値と，変わったステップ数を返す．
- 音程は 3 チャンネル別々の辞書，音量は 4 チャンネル共通の辞書．式にするのは「辞書化した後の楽譜」で，照合もそれに対して行う．

### 5.2 繰り返しの検出（`find_loop`，`--detect-loop`）

- 周期 `P`（16 ステップ〜全体の半分）ごとに，「ステップ `k` と `k+P` で，鳴っているか・音程が違う」割合を 3 チャンネルで数える．
- 最小の割合が 0.2 以下なら採用（最小との差が 0.02 以内の候補のうち，いちばん短い `P`．倍の周期を選ばないため）．見つからなければ全体を式にして，その旨を stderr に出す．
- 要求文は波形の MAE で探す方式．楽譜の上で探す方式に変えた理由：周期がステップ単位でそろう，MP3 の符号化や残響による波形の差に左右されない，計算が軽い．
- 要求文の「約 646,550 サンプル」は未確認．

### 5.3 クロマ一致率（`chroma_match`）

- ステップごとに，65〜2000 Hz のパワーを 12 の音名に振り分けたベクトル（クロマ）を，元の音声と「式が鳴らす音（参照シンセ）」の両方で作る．
- 一致率 = 元の音声が無音でないステップ（最大 RMS の -50 dB 以上）での，コサイン類似度の平均．
- オクターブ違いは区別しない．音色の違いは無視される．高ければよい採譜とは限らない（目安の数値）．

## 6. テスト一覧とステップ

フィクスチャの曲は，テストコードに書いた自作の短い楽譜（3 声 + ノイズ，64 ステップ）を参照シンセで鳴らしたもの．

### PR 1：`feature/distill-synth`（楽譜 → 式）

| ID | 内容 | 判定 |
|---|---|---|
| F1 | `fft`：インパルス，ビン 5 のサイン，乱数 64 点 | 平坦／ビン 5 だけ立つ／素朴な DFT と 1e-9 以内で一致 |
| F2 | `fft`：長さ 0，3，100 | `std::invalid_argument` |
| F3 | `magnitude_spectrum`：1 kHz サイン（8000 Hz，窓 1024，FFT 4096） | 最大のビンが 1 kHz ± 1 ビン．窓より長い FFT は 0 詰め |
| SC1 | `make_tuning(8000)` | `cycle_bits` 13，増分が §2 の 12 個．全 60 音で平均律との差が 10 セント以内 |
| SC2 | `make_tuning`：4000，11025，44100，48000 | 増分が 32〜126．全音で差が 30 セント以内 |
| SC3 | `synth_byte`：全チャンネル無音／Ch0 だけ音 33・音量 3 | 128 ／ 値は 128 ± 36 の 2 値で，周期が `note_frequency` と合う |
| SC4 | `synth_byte`：全チャンネル最大音量で全ステップ | 2〜254 に収まる |
| SC5 | `synth_audio` の Ch2（三角波）をスペクトルで見る | 最大のビンが `note_frequency` ± 1 ビン |
| PT1 | `compress_patterns`：同じブロックの繰り返し，`tolerance` 0 | パターン数が種類の数．`expand_patterns` で元に戻る |
| PT2 | 1 ステップだけ違うブロック，`tolerance` 0 / 1 | 2 パターン ／ 1 パターンで `changed` 1 |
| PT3 | 93 種類以上のブロック | パターン数が 92 以下．`tolerance` が上がり，`changed` が実際の差と合う |
| PT4 | 端数（ステップ数が 8 の倍数でない），空のトラック | 0 で埋まる ／ `std::invalid_argument` |
| SY1 | `build_synth_program`：フィクスチャの曲，loop あり・なし | `first_mismatch` が空（全 `t` + 境界） |
| SY2 | 同じ式を js / c で emit → `parse_expression` → 評価 | 参照シンセと全 `t` で一致（往復） |
| SY3 | 乱数の楽譜（シード固定，200 ステップ），全音程・全音量を含む | SY1 と同じ |
| SY4 | 1 回再生の式 | `guarded_length` が `N·L`．`t ≥ N·L` で 128 |
| SY5 | ノイズの式（§3 の基準） | 採用した候補が基準を満たす |
| SY6 | 式のバイト数（フィクスチャの曲，js） | 2000 バイト以下（固定部分が膨らんでいないことの確認） |

- コミット：`feat(audio): FFT を追加` → `feat(distill): 楽譜の型と参照シンセを追加` → `feat(distill): パターン辞書を追加` → `feat(distill): 楽譜から式を作る`．
- 手元で 1 回：フィクスチャの式を `node` と C コンパイラで評価し，IR の評価と先頭 10 万サンプルが一致することを確かめる（式の形が新しいため．結果は観測メモに書く）．

### PR 2：`feature/distill-transcribe`（音声 → 楽譜）

| ID | 内容 | 判定 |
|---|---|---|
| TP1 | クリック列：128 BPM と 97.3 BPM，位置を 300 サンプルずらす | BPM が ± 0.05，`offset` が ± 80 サンプル |
| TP2 | `--bpm` を与えた場合 | その BPM のまま，`offset` だけ推定 |
| TP3 | 無音，1 秒未満の入力 | 例外（1 行のメッセージ） |
| TR1 | 単音：音 0〜23 を低音で，音 12〜59 を上の声で 1 音ずつ | すべて正しい音 |
| TR2 | 単旋律（Ch0 だけ，64 ステップ） | 音程の一致 98 % 以上．ほかのチャンネルは 90 % 以上が休符 |
| TR3 | フィクスチャの曲（3 声 + ノイズ） | 上の 2 声（組として）95 % 以上，低音 90 % 以上，休符かどうか 90 % 以上 |
| TR4 | TR3 と同じ楽譜を，倍音が `1/h` の音色・+10 セント・ステップ内で減衰する音で鳴らしたもの | 上 90 % 以上，低音 85 % 以上 |
| TR5 | ノイズ：決めたステップにだけ白色雑音を足す | 検出率 80 % 以上．誤検出は全ステップの 10 % 以下 |
| TR6 | 無音，ステップ 1 つ分より短い入力 | 全休符 ／ 例外 |
| CH1 | 同じ信号どうし／1 オクターブ上／半音上 | 0.99 以上／0.9 以上／0.5 以下 |
| CH2 | 元が無音 | NaN，`steps` 0 |
| LP1 | 24 ステップの楽譜を 3 回くり返す／1 割のステップを変える | `steps` 24 ／ 24 |
| LP2 | 繰り返しのない乱数の楽譜 | 空 |

- TR2〜TR5 の合格線は仮の値．届かない場合はまずアルゴリズムを直す．線を下げるときは理由を報告に書く（黙って下げない）．
- コミット：`feat(distill): テンポ推定を追加` → `feat(distill): 採譜を追加` → `feat(distill): クロマ一致率と繰り返し検出を追加`．

### PR 3：`feature/distill-cli`（サブコマンド）

| ID | 内容 | 判定 |
|---|---|---|
| DC1 | `distill a.wav -o o.txt` | 既定値：8000 / js / bpm なし / loop なし / tolerance 0 |
| DC2 | 不正な引数：入力なし，`-o` なし，`--bpm 0`，`--tolerance 9`，`--rate 3999`，未知オプション | `UsageError`，1 行 |
| DC3 | フィクスチャの曲の WAV → `distill` → `render` | 終了コード 0．書き戻した WAV から採譜し直すと TR3 と同じ合格線を満たす |
| DC4 | DC3 に `--dialect c`／`--loop`／`--detect-loop`（曲を 3 回くり返した WAV） | パースできる ／ ガードが無い ／ 式の長さが 1 周分 |
| DC5 | stderr の内容 | §2 の各行が出る．`out` には何も出ない（`-o -` のときは式だけ） |
| DC6 | 読めない入力，出力先ディレクトリが無い，1 ステップより短い音声 | 終了コード 1 で 1 行 |

- コミット：`feat(cli): distill サブコマンドを追加` → `docs: distill の説明を追加`（README，`CLAUDE.md`，`docs/TODO.md`）．
- 手元で 1 回：実曲（195 秒）を `distill` にかけ，式のバイト数・クロマ一致率・処理時間を観測メモに書く．`render` で WAV にして，聴いて確認するパスを報告する．

### 進め方

- PR ごとに Issue を 1 つ作る → `dev` から作業ブランチ → code-reviewer（sonnet）を 1 回 → PR → Copilot レビューを 1 回（3 本ともロジックの変更）→ マージ → Issue をクローズ．
- この計画ファイルは PR 1 の最初のコミットに入れる．
- PR を 1 本マージするごとに報告して止まる（次の PR は「次」と言われてから．区切りごとに `/compact` を勧める）．
- `CLAUDE.md` の編集（§9）は，この計画の承認をもって承認済みとして扱う．PR 3 で行う．

## 7. テストで拾えない所（Review Focus）

1. **実曲での採譜の出来**．合成音のテストは通っても，実曲で「それっぽく」聞こえるかは別．人間が聴いて判断する（PR 3 の報告に WAV と式のパスを書く）．
2. ノイズの音色と，4 チャンネルの音量のバランス（定数は §3 のとおり固定．聴いて直す）．
3. 本物の JS / C 処理系での値（PR 1 で手元で 1 回確認する．CI では見ない）．
4. テンポが一定でない曲，3 連符，途中で拍がずれる曲．
5. `render --ref` の SNR は，この式では意味のある値にならない（波形を再現しないため）．

## 8. 今回やらないこと（`docs/TODO.md` に書く）

- ディレイ（D7），`winmm` で再生する C++ ファイル，自己完結 JS（D2）．
- 式ファイルを直接入力にする（D4）．
- IR のノード追加（D8）．同じ部分式に名前を付ける仕組み（式の固定部分を縮められる見込み）．
- 楽譜のテキスト入出力（採譜結果を人間が直してから式にする）．
- 矩形波のデューティ比，ビブラート，アルペジオ，ステップ内の減衰．
- パターン番号の 2 文字化，1 拍あたりのステップ数の指定，チャンネルごとの音量の自動調整．
- 旧 Phase 3 の `notes`（単旋律の `t*table[t>>k]` 型）．`distill` の Ch0 だけを出すオプションとして後で足せる．
- `dev → main` のマージとリリース．

## 9. `CLAUDE.md` の変更（PR 3 で行う）

- 「前提」：`（notes / evolve 方式）` → `（distill / evolve 方式）`．
- フェーズ表の Phase 3：`distill`｜採譜（3 声 + ノイズ）→ パターン辞書 → シンセの式｜状態．
- 技術スタック：「FFT が必要になったら相談する」→「FFT は自前（`audio/fft`）．決定は `docs/plan-phase3.md` の D3」．
- ディレクトリ構成に §2 のファイル，CLI に `distill` の行を足す．

## 10. 要求文との対応

| 要求文 | この計画 |
|---|---|
| `BeatLoader`（式ファイル → PCM） | 作らない．Phase 2 の `parse_expression` + `render_bytes` で足りる（D4 で入力は音声だけ） |
| `LoopDetector`（波形の MAE） | `distill/loop`（楽譜の上で探す．`--detect-loop`） |
| `PolyphonicTranscriber`（自前 FFT，3 帯域，Ch3 のオンセット） | `audio/fft` + `distill/tempo` + `distill/transcribe`（帯域の分け方は D9） |
| `PatternCompressor`（8 ステップ，ハミング距離） | `distill/pattern` |
| `BytebeatEmitter`（安全文字テーブル，`--out-js`，`--out-cpp`） | `distill/synth` が IR を作り，既存の `emit` が出す（エスケープは emit が処理済み．D2） |
| MIDI ノート 0..47 | 0..59（C2〜B6） |
| サイズ・処理時間・クロマ一致率を標準出力に | stderr に出す |
| 生成した `.cpp` をコンパイルして確認 | c 方言の式を手元で 1 回コンパイルして値を確かめる（PR 1） |
| `/W4`，`-Wall -Wextra` | 既存の設定（`-Wpedantic` 付き，警告はエラー）のまま |

## 11. 結果と，計画から変えた点（2026-11-28）

PR は 2 本になった（1 本目：楽譜 → 式．2 本目：採譜と `distill` サブコマンド）．実曲で試して採譜を直す作業が 2 本目と 3 本目にまたがったため，まとめた．

**式（§3）**

- ノイズは候補 3（乱数テーブル）．
- 辞書が 92 パターンを超えたら，並び順のパターン番号を 2 文字（92 進 2 桁）にする．計画の「許容誤差を自動で上げる」は，実曲で楽譜の 2 割ほどが勝手に変わったのでやめた．まとめるかどうかは `--tolerance` に任せる．
- 音程の辞書に入れる前に，休符を同じブロックの音で埋める．

**採譜（§4）**

- テンポ：オンセットの強さは振幅でなくパワーの増分で測る（振幅だと時刻が約 110 サンプル早く出た）．探索範囲は 90〜180 BPM（70〜180 だと倍・半分の両方が入り，実曲で半分のテンポを選んだ）．最初のステップは入力の先頭にいちばん近い境目にする（`offset` は負にもなる）．
- 低音：倍音の和ではなく，低音域（C2〜G3）のスペクトルの山のうち，十分に強くていちばん低いものを取る．倍音の和で選ぶと，旋律の音が別の低音候補の倍音に重なって半音ずれた．音域は 0〜19（計画は 0〜23）．
- 取った音は消さずに，「基音 × 見込みの倍音比」だけ引く．上の声は 1/h，低音は曲全体から見積もった倍音比（ステップごとの比の 25 パーセンタイル）．消すと，他の音の倍音に重なる和音の音まで消えた．
- 音量の基準は全チャンネル共通（各ステップでいちばん強い音の 90 パーセンタイル）．チャンネルごとにすると，鳴っていないチャンネルの雑音が音になった．
- ノイズ：高域のパワーの中央値で雑音の量を見積もり，立ち上がりの大きさを曲の中の大きい立ち上がりと比べて音量を決める．
- 後処理は，オクターブ違いの取り違えだけを直す（1 ステップだけ違う音をすべて直すと，経過音が消える）．
- テストの入力は折り返し雑音のない音（`dfx::render_clean`）．参照シンセの出力そのものでも 3 声そろっていれば採譜できる（TR8）．

**そのほか（§5）**

- 繰り返しの合格線は食い違い 0.3 以下（計画は 0.2）．どちらも休符の組は数えない．

**合成音のテストでの値**（合格線は計画のまま．下げたものは無い）

| テスト | 結果 |
|---|---|
| TR2 単旋律 | 上の声 100 % |
| TR3 3 声 + ノイズ | 上の 2 声 98.4 %，低音 100 %，ノイズ 16 / 16 |
| TR4 別の音色 | 上の 2 声 92.2 %，低音 100 % |
| TR5 雑音の立ち上がり | 8 / 8，誤検出 0 |
| DC3 式にして鳴らし，採譜し直す | 上の 2 声 98.4 %，低音 100 % |

実曲での数値は `docs/TODO.md` の観測メモ．
