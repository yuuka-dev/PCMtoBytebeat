# Phase 1 実装計画：`encode --mode table`（MVP）

> **For agentic workers:** superpowers:executing-plans でこのセッション内に実装する（タスクごとのサブエージェントなし．最後にブランチ全体のレビューを 1 回）．
> 各タスクは「テストを書く → 失敗を確認 → 実装 → 全テスト通過 → コミット」．タスクの間で止まらない．
> 2026-11-28 承認済み（ライセンスのみ GPL に変更．README と CI を追加）．

- **Goal**：WAV / MP3 / FLAC を読み，PCM を文字列リテラルに詰めた Bytebeat 式（js / c 方言）を出力する CLI `wav2beat` を作る．
- **Architecture**：`decode → (trim) → resample → quantize → IR 構築 → IR 評価でビット一致検証 → emit`．式は必ず IR（AST）経由で出し，文字列連結で組み立てない．
- **Tech Stack**：C++20 / CMake（VS 2026 ソリューションは CMake から生成）/ dr_libs / doctest．
- **Spec**：`CLAUDE.md`（リポジトリ直下）．

---

## 0. 決定事項（2026-11-28 承認済み）

D1〜D5 は既定のとおり．D6 は GPL に変更．

| # | 論点 | 決定 | 選ばなかった案 |
|---|---|---|---|
| D1 | VS 2026 ソリューションの作り方 | **CMake から生成**（`build/vs2026/` に出力，コミットしない） | 手書きの `.sln` / `.vcxproj` をコミット（GCC / Clang 用に CMake と二重管理になる） |
| D2 | C 方言 × 8bit | **文字列リテラルを 2 回出す**（式サイズ約 2 倍，純粋な式のまま） | C 方言では 8bit をエラーにする |
| D3 | CLAUDE.md の構成に無いファイルの追加 | **`src/cli/args.*` と `src/cli/commands.*` を足す**（引数解析とパイプラインを単体テストするため．`main.cpp` は分岐だけ） | 全部 `main.cpp` に書く（CLI のテストは exe 起動のみ） |
| D4 | GitHub リポジトリ | **`yuuka-dev/PCMtoBytebeat` をステップ 0 で public 作成** | 名前を `wav2beat` にする／Phase 1 完了後に作成 |
| D5 | `CLAUDE.md` を公開リポジトリに入れるか | **入れる**（仕様書として．秘密情報は無い） | 入れない（`.gitignore` に追加） |
| D6 | ライセンス | **GPL-3.0-or-later**（`LICENSE` をステップ 0 で追加．各ソースの先頭に `SPDX-License-Identifier: GPL-3.0-or-later` を 1 行入れる） | MIT／後で決める |

理由の補足：

- **D1**：CLAUDE.md が「MSVC / GCC / Clang でビルドできること」「CMake 3.20 以上」と決めているので，CMake を正とする．VS 2026 用ジェネレータ（`Visual Studio 18 2026`）は CMake 4.2 以上が必要で，このマシンでは VS 同梱の CMake 4.2.3 が使える（PATH には無い）．
- **D2**：8bit は 1 サンプルの復号に文字列を 2 回引く．JS は `s="…",` と 1 回代入して使い回せるが，C は「式だけ」では変数を宣言できない．
- **D6**：指定は「GNU」で版は未指定だったので GPL v3 と解釈した．同梱する dr_libs（Public Domain / MIT-0）と doctest（MIT）は GPL v3 と両立する．

## 1. 確認済みの事実／未指定で解釈した点

**確認済み（このマシン・プレイヤーのソース）**

- VS：Community 2026（18.4，MSVC 14.50）．VS 2022 は入っていない → CLAUDE.md の「VS 2022」表記は VS 2026 で読み替える．
- `cmake` は PATH に無い．VS 同梱版（4.2.3）をフルパスで使う．`gcc` / `clang` / `ninja` は Windows 側に無い．`node` はある．
- GitHub のログインは `yuuka-dev`（README テンプレートの `yuuka_overdose` とは違う．バッジ URL は `yuuka-dev` で書く）．
- Dollchan プレイヤー（`src/audio-processor.mjs`，commit `f16dae4`）：
  - 式は `(function(t){ return 0,\n式\n}).call(globalThis, t)` として非 strict で評価される → カンマ式と未宣言変数への代入（`s="…",`）が使える．
  - Bytebeat モードは `funcValue & 255`．`t` は整数で渡される．
  - `Math` のプロパティ名（`abs`，`E`，`PI` など）がローカル変数として先に定義される → 変数名は `s` を使い，これらと衝突させない．

**未指定なので解釈した点**（違っていたら指摘してほしい）

| 項目 | 解釈 |
|---|---|
| `info` の出力先 | stdout（`info` はそれ自体が成果物なので） |
| `--dither` の既定 | `none`（CLI 表記で先頭にあるため） |
| `--loop` なしで `t` が末尾を超えたとき | 128（無音）を返す．`t<N?…:128` の形で囲う（JS は範囲外が NaN，C は未定義動作になるため，範囲外を引かせない） |
| CLI のメッセージ言語 | 英語（ASCII）．Windows コンソールのコードページで文字化けしないため |
| 式ファイルの末尾改行 | 付けない（ファイルサイズ ＝ 表示する「式のバイト数」） |
| `.gitignore` の「出力式ファイル」 | `out/` と `*.beat.txt`．出力例は `-o out/xxx.beat.txt` |
| TPDF ディザの乱数 | 固定シードの自前 PRNG（splitmix64）．同じ入力なら毎回同じ式になる．`std::` の分布は処理系ごとに結果が変わるので使わない |
| 終了コード | 0 成功／1 実行時エラー／2 引数エラー |
| `--rate` の範囲 | 1000〜96000．8000 以外のときは「プレイヤー側のサンプルレートも合わせること」を stderr に出す |

## 2. ファイルごとの責務

```
CMakeLists.txt            3 ターゲット：wav2beat_core（静的 lib）/ wav2beat（exe）/ wav2beat_tests
CMakePresets.json         vs2026 プリセット（configure / build / test）
.gitignore .gitattributes build/ out/ 音声ファイル 出力式を除外．改行は LF に統一
src/main.cpp              wmain（Windows）/ main → parse_args → run_* → 例外を 1 行にして終了コードへ
src/cli/args.*            引数列 → InfoOptions / EncodeOptions．不正なら UsageError            （D3）
src/cli/commands.*        run_info / run_encode．各モジュールをつなぐだけ．出力先は ostream で受ける （D3）
src/audio/decode.*        dr_libs ラッパ．パス → float モノラル + サンプルレート + 元情報
src/audio/resample.*      Kaiser 窓 windowed-sinc リサンプラ
src/audio/quantize.*      float → 6bit / 8bit コード．TPDF ディザ．逆変換
src/beat/ir.*             式の AST，ファクトリ関数，評価器（JS 意味論）
src/beat/emit.*           IR → 式テキスト（js / c）．括弧付け，文字列エスケープ
src/encode/table.*        コード列 → 文字列パッキング → IR 構築
third_party/dr_libs/      dr_wav.h dr_mp3.h dr_flac.h LICENSE
third_party/doctest/      doctest.h LICENSE.txt
third_party/README.md     取得元 URL・コミットハッシュ・ライセンス名
tests/fixtures.*          サイン波 / スイープ / 無音 / DC / 矩形波，WAV・FLAC・MP3 の生成
tests/test_*.cpp          モジュールごとに 1 ファイル
```

主なインターフェース（名前空間 `w2b`）：

```cpp
// audio/decode.hpp
enum class SourceFormat { Wav, Flac, Mp3 };
struct DecodedAudio { std::vector<float> mono; uint32_t sample_rate; uint32_t channels; uint64_t frames; SourceFormat format; };
DecodedAudio decode_file(const std::filesystem::path& path);            // 失敗時は std::runtime_error

// audio/resample.hpp
std::vector<float> resample(std::span<const float> in, uint32_t in_rate, uint32_t out_rate);

// audio/quantize.hpp
enum class Dither { None, Tpdf };
std::vector<uint8_t> quantize(std::span<const float> in, int bits, Dither dither);
float   dequantize(uint8_t code, int bits);
uint8_t output_byte_of(uint8_t code, int bits);                          // 6bit: code<<2 ／ 8bit: code

// beat/ir.hpp
struct Program { std::vector<std::string> tables; NodePtr root; };       // NodePtr = shared_ptr<const Node>
double  eval(const Program& p, double t);
uint8_t output_byte(double v);                                           // ToInt32(v) & 255

// beat/emit.hpp
enum class Dialect { Js, C };
std::string emit(const Program& p, Dialect d);

// encode/table.hpp
inline constexpr int kCharBase = 35;                                     // '#'
std::string pack6(std::span<const uint8_t> codes);
std::string pack8(std::span<const uint8_t> codes);
Program build_table_program(std::span<const uint8_t> codes, int bits, bool loop);

// cli/commands.hpp
int run_info(const InfoOptions& o, std::ostream& out, std::ostream& err);
int run_encode(const EncodeOptions& o, std::ostream& out, std::ostream& err);
```

モジュールごとの決定事項：

- **decode**：形式は拡張子ではなく先頭バイトで判定（`RIFF` / `RF64` → WAV，`fLaC` → FLAC，それ以外は MP3 として試す）．多チャンネルは平均してモノラル化．Windows は `wmain` + dr_libs の `_w` 系 API で日本語パスを通す．
- **resample**：阻止域 80 dB（Kaiser β ≈ 7.857）．低い方のナイキスト周波数を `f_n` として，通過域端 `0.9 f_n`，カットオフ `0.95 f_n`，阻止域端 `f_n`．比を既約分数 L/M にして位相ごとの係数を持つ（44100 → 8000 で 80 位相 × 約 554 タップ）．位相ごとに係数和を 1 に正規化（DC ゲイン 1）．端はゼロ延長．出力長は `ceil(入力長 × out / in)`．同じレートならコピー．
- **quantize**：6bit は `code = clamp(floor(x*31 + d + 0.5) + 32, 0, 63)`，8bit は `clamp(floor(x*127 + d + 0.5) + 128, 0, 255)`．`d` はディザ（none なら 0，tpdf なら `u1 - u2`）．NaN は中点．無音はどちらも出力バイト 128 になる．
- **commands（run_encode）**：`--start` / `--duration` は元のサンプルレートで切ってからリサンプル．emit の前に「全 `t` で IR を評価 ＝ 量子化 PCM」を毎回確認し，不一致なら内部エラーで終了．式が 1 MiB 超で警告．`t` が 2^31 以降は保証しない旨を stderr に 1 行．

## 3. IR のノード種別

値は JS の Number と同じ `double`．ビット演算は ToInt32，シフト量は `& 31`（JS 意味論）．

| ノード | 子 | emit | 評価（JS 意味論） |
|---|---|---|---|
| `Const` | – | `123`（負数は `(-1)`） | その値．Phase 1 では整数のみ emit する |
| `T` | – | `t` | 引数 `t` |
| `Add` `Sub` `Mul` | 2 | `a+b` `a-b` `a*b` | double 演算 |
| `IDiv` | 2 | `(a/b\|0)`（常に括弧つき） | `ToInt32(a/b)`．0 除算は 0 |
| `Mod` | 2 | `a%b` | `fmod`（符号は被除数に従う） |
| `Shl` `Shr` | 2 | `a<<b` `a>>b` | ToInt32 してシフト（`>>` は算術シフト） |
| `Lt` | 2 | `a<b` | 1 または 0 |
| `Cond` | 3 | `c?a:b` | `c` が 0 / NaN 以外なら `a` |
| `Index` | 1（+ テーブル番号） | js：`"…".charCodeAt(i)` ／ c：`"…"[i]` | `tables[k][trunc(i)]`．範囲外は NaN |

- 括弧は優先順位と結合性から最小限に付ける（`* / %` ＞ `+ -` ＞ `<< >>` ＞ `<` ＞ `?:`．この範囲では JS と C で順位が同じ）．
- **テーブルの出し方は emit が決める**：js 方言で同じテーブルが 2 回以上参照されるときだけ，先頭に `s="…",` を 1 回出して `s.charCodeAt(i)` で引く．1 回なら直接埋める．c 方言は常に直接埋める（D2）．
- テーブルの中身は印字可能 ASCII（32〜126）のみ．それ以外が入っていたら emit が例外を投げる．
- **方言差が出る構文は作らない**：素の `/`（JS は浮動小数，C は整数）はノードとして持たず `IDiv` だけにする．table 方式は負数の `>>` `%` `<<` と 0 除算を生成しない．
- **今回入れないノード**（Phase 2 以降で必要になったら足す）：`& | ^ ~`，単項マイナス，`<` 以外の比較，浮動小数の除算，`Math` 関数，変数束縛．

## 4. 文字列パッキングと復号式

**共通**：6bit 値 `v`（0〜63）を文字コード `v + 35` に対応させる．範囲は `#`（35）〜 `b`（98）の連続 64 文字．

- 35 始まりにする理由：どの 64 文字の窓を選んでも `\`（92）と `?`（63）は必ず入る．35 始まりなら空白と `"` を外せるので，エスケープが必要なのは `\` だけになる（32 始まりだと `"` も増える）．
- エスケープ：
  - js：`\` → `\\`
  - c ：`\` → `\\`．加えて直前が `?` の `?` を `\?` にする（`??` の並びを作らない → トライグラフにならない）．
  - `"` は範囲外だが，emit は汎用なので `\"` も処理する．

以下，`N` はサンプル数，例は `N = 8000`．

### 6bit（1 文字 = 1 サンプル）

出力バイト ＝ `(c - 35) << 2`（0，4，…，252．無音は `C` ＝ 128）．

| | 例 |
|---|---|
| js | `t<8000?"…".charCodeAt(t)-35<<2:128` |
| js `--loop` | `"…".charCodeAt(t%8000)-35<<2` |
| c | `t<8000?"…"[t]-35<<2:128` |
| c `--loop` | `"…"[t%8000]-35<<2` |

サイズの目安：1 サンプルあたり約 1.016 文字（`\` のエスケープ分）→ 8000 Hz で約 8.1 KB/秒．

### 8bit（3 サンプル = 4 文字）

- 3 サンプル `b0 b1 b2` を 24bit にして上位から 6bit ずつ `v0 v1 v2 v3` に分ける（base64 と同じ並び）．端数は 128 で埋める．文字列長は `4 * ceil(N/3)`．
- 復号は `t` だけで決まる：`k = t%3`，文字位置 `i = t + (t/3|0)` として

  ```
  出力 = ((v[i] << 6 | v[i+1]) >> (4 - 2k)) & 255
  ```

- `(c[i]-35)*64 + (c[i+1]-35) = c[i]*64 + c[i+1] - 2275` とまとめ，末尾の `& 255` はプレイヤー（`& 255`）と `putchar` に任せて省く．

| | 例 |
|---|---|
| js | `s="…",t<8000?s.charCodeAt(t+(t/3\|0))*64+s.charCodeAt(t+(t/3\|0)+1)-2275>>4-t%3*2:128` |
| js `--loop` | `s="…",s.charCodeAt(t%8000+(t%8000/3\|0))*64+s.charCodeAt(t%8000+(t%8000/3\|0)+1)-2275>>4-t%8000%3*2` |
| c | `t<8000?"…"[t+(t/3\|0)]*64+"…"[t+(t/3\|0)+1]-2275>>4-t%3*2:128`（同じリテラルが 2 回） |
| c `--loop` | `"…"[t%8000+(t%8000/3\|0)]*64+"…"[t%8000+(t%8000/3\|0)+1]-2275>>4-t%8000%3*2` |

（表中の `\|` は Markdown の都合．実際の式は `|`．）

手計算での確認（`{0, 128, 255}` → `v = 0, 8, 3, 63` → `"#+&b"`）：

- `t=0`：`35*64+43-2275 = 8`，`8>>4 = 0`
- `t=1`：`43*64+38-2275 = 515`，`515>>2 = 128`
- `t=2`：`38*64+98-2275 = 255`，`255>>0 = 255`

サイズの目安：1 サンプルあたり約 1.35 文字 → 8000 Hz で js 約 10.8 KB/秒，c 約 21.7 KB/秒．

## 5. テスト一覧（doctest）

フィクスチャはすべてコードで生成する．音声ファイルはリポジトリに入れない．

**test_resample**

| ID | 内容 | 判定 |
|---|---|---|
| R1 | 1 kHz サイン 44100 → 8000（1 秒） | 長さ 8000．中央 80% で振幅誤差 ±0.1 dB 以内，上向きゼロ交差数が期待値 ±1 |
| R2 | 5 kHz サイン 44100 → 8000 | 中央 80% の RMS が入力比 −70 dB 以下 |
| R3 | 3 kHz サイン 44100 → 8000（通過域の端寄り） | 振幅誤差 ±0.1 dB 以内 |
| R4 | DC 0.25 | 中央部が 0.25 ± 1e-5 |
| R5 | 無音 | すべて 0 |
| R6 | 同一レート | 入力と完全一致 |
| R7 | 1 kHz サイン 4000 → 8000（アップサンプル） | 長さ 2 倍，振幅誤差 ±0.1 dB 以内 |
| R8 | 1 kHz サイン 48000 → 8000，22050 → 8000 | 振幅誤差 ±0.1 dB 以内 |
| R9 | 空の入力 | 空を返す |

**test_quantize**

| ID | 内容 | 判定 |
|---|---|---|
| Q1 | 6bit 全 64 コードの往復（dequantize → quantize） | 一致 |
| Q2 | 8bit 全 256 コードの往復 | 一致 |
| Q3 | 境界値 | `0 → 32 / 128`，`+1 → 63 / 255`，`−1 → 1 / 1`，`±2 → 63, 0 / 255, 0`，`NaN → 32 / 128` |
| Q4 | フルスケール矩形波（6bit） | コードは 1 と 63 だけ |
| Q5 | TPDF：同じ入力を 2 回 | 出力が完全一致（決定的） |
| Q6 | TPDF：0.3 LSB の DC を 10 万サンプル | 平均が 0.3 ± 0.02 LSB．各コードは ±1 以内（none だと 0 に張り付く） |
| Q7 | `output_byte_of` | 6bit は `code<<2`，8bit は `code` |

**test_ir**

| ID | 内容 | 判定 |
|---|---|---|
| I1 | 四則と `IDiv` / `Mod` | `IDiv(7,2)=3`，`IDiv(-7,2)=-3`，`IDiv(1,0)=0`，`Mod(7,3)=1`，`Mod(-7,3)=-1` |
| I2 | シフトと ToInt32 | `Shl(1,31)=-2147483648`，`Shl(1,32)=1`，`Shr(-8,1)=-4`，`Shr(2^32+5,0)=5` |
| I3 | `Lt` / `Cond` | 1 / 0．`Cond` は NaN と 0 を偽とする |
| I4 | `Index` | 範囲内は文字コード，範囲外は NaN |
| I5 | `output_byte` | `256→0`，`-1→255`，`252→252`，`NaN→0` |
| I6 | 同じ部分木を 2 か所で共有 | 正しく評価できる |

**test_emit**

| ID | 内容 | 判定 |
|---|---|---|
| E1 | 括弧付け | `(t+1)*2`，`a-(b-c)`，`a-b-c`，`t%8%3*2`，`(t%8/3\|0)`，`t<8?1:2`，`…-35<<2` が期待どおりの文字列 |
| E2 | js：印字可能 95 文字すべてを含むテーブル | テスト側で JS の規則どおりにエスケープを解いて元と一致．エスケープされるのは `\` と `"` だけ |
| E3 | c：同上 | テスト側で「トライグラフ置換 → エスケープ解除」の順に処理して元と一致 |
| E4 | c：`??=` など 9 種のトライグラフ，`???`，末尾 `??` | 出力に `??` の並びが無い．E3 と同じ往復が一致 |
| E5 | 末尾が `\`，`\` の直後が `"` | 往復が一致 |
| E6 | テーブルの参照回数 | js：2 回参照で `s="…",` が 1 回だけ／1 回参照は直接埋め込み．c：2 回参照でリテラルが 2 回 |
| E7 | 印字不能文字を含むテーブル | 例外 |
| E8 | 負の定数 | `(-1)` と出る（`--` にならない） |

**test_table**

| ID | 内容 | 判定 |
|---|---|---|
| T1 | `pack6`：全 64 値 | 文字がすべて 35〜98，逆算して一致 |
| T2 | `pack8`：全 256 値（N=256，端数あり） | 長さ 344，文字がすべて 35〜98，復号式で一致 |
| T3 | 6bit 非ループ：全 64 値 + 乱数 1000 個 | `t∈[0,N)` で `output_byte(eval) == code<<2`．`t = N, N+1, 10N` で 128 |
| T4 | 6bit ループ | `t∈[0,3N)` で `code[t%N]<<2` |
| T5 | 8bit 非ループ：N = 1, 2, 3, 4, 5, 256, 1000 | ビット一致．`t ≥ N` で 128 |
| T6 | 8bit ループ：同じ N | `t∈[0,3N)` でビット一致 |
| T7 | emit した文字列の往復（js / c × 6 / 8bit，全値） | リテラルを取り出してエスケープを解き，復号式を整数演算で当てて元と一致 |
| T8 | ゴールデン | `{0,32,63}` 6bit js → `t<3?"#Cb".charCodeAt(t)-35<<2:128`，c → `t<3?"#Cb"[t]-35<<2:128`，loop → `"#Cb".charCodeAt(t%3)-35<<2`．`{0,128,255}` 8bit js → `s="#+&b",t<3?s.charCodeAt(t+(t/3\|0))*64+s.charCodeAt(t+(t/3\|0)+1)-2275>>4-t%3*2:128` |

**test_decode**

| ID | 内容 | 判定 |
|---|---|---|
| D1 | WAV 16bit モノラル 44100 のサイン（dr_wav の書き出しで生成） | レート・ch・フレーム数が一致，サンプル誤差 1/32768 以内 |
| D2 | WAV ステレオ（L=0.5，R=0.25 の DC） | モノラル 0.375 |
| D3 | WAV float32 で振幅 1 超 | そのまま通す（クリップは quantize の担当） |
| D4 | FLAC 16bit モノラル（テスト側の最小 verbatim エンコーダで生成） | ビット一致 |
| D5 | MP3（無音の MPEG-1 Layer III フレームを 10 個生成） | レート 44100，フレーム数 > 0，全サンプルの絶対値 < 1e-4 |
| D6 | 存在しないパス／空ファイル／乱数バイト列 | 例外（メッセージにパスを含む） |
| D7 | 日本語を含むパス（`テスト音.wav`） | 読める |

**test_cli**

| ID | 内容 | 判定 |
|---|---|---|
| C1 | `encode in.wav -o out.txt` | 既定値：table / 8000 / 6bit / js / dither none / loop なし |
| C2 | 不正な引数（`--bits 7`，`--dialect py`，`--rate 0`，`--mode notes`，未知オプション，`-o` なし，入力なし） | `UsageError`，メッセージは 1 行 |
| C3 | `run_encode`：1 kHz サイン WAV 1 秒 | ファイルができる．末尾改行なし．サイズ ＝ stderr に出したバイト数．stderr にモード・レート・バイト数・秒数 |
| C4 | `-o -` | 式は `out` だけ，情報は `err` だけに出る |
| C5 | `--start 0.25 --duration 0.5` | サンプル数 4000．`--start` が曲長を超えたら終了コード 1 で 1 行 |
| C6 | 式が 1 MiB を超える入力（8000 Hz で 140 秒のサイン） | stderr に警告 |
| C7 | `run_info` | 形式・レート・ch・秒数が出る |
| C8 | 出力先ディレクトリが無い | 終了コード 1 で 1 行 |
| C9 | `--rate 11025` | stderr に「プレイヤー側のレートを合わせる」注意 |

**テストで拾えない所（Review Focus）**

1. emit した**テキスト**を本物の JS / C 処理系で評価する自動テストは無い（Phase 2 の `render` が担当）．代わりにステップ g の完了前に手元で 1 回確認する：`node` で js 式を全 `t` 評価して期待バイト列と比較，c 式は短いクリップを `cl` でコンパイルして比較．スクリプトはリポジトリに入れない．
2. MP3 は「無音フレームが読める」ことしか自動テストできない（エンコーダが無いため）．実ファイルでの確認は `wav2beat info` で人間が行う．
3. GCC / Clang でのビルドは Windows 側に環境が無いので，GitHub Actions（Task 2）で確認する．
4. c 方言の長い式は MSVC の文字列リテラル長の上限に当たる見込み（未検証）．c 方言は GCC / Clang 前提とする．
5. プレイヤーの URL 共有が壊れる式サイズは未検証（1 MiB の警告は目安）．

## 6. ステップ

ビルドと確認のコマンド（全ステップ共通．PowerShell）：

```powershell
$vs = "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
& "$vs\cmake.exe" --preset vs2026                 # build/vs2026/ にソリューションを生成
& "$vs\cmake.exe" --build --preset vs2026-debug
& "$vs\ctest.exe" --preset vs2026-debug           # 期待：全テスト通過
```

| # | 内容 | 追加するテスト | コミット |
|---|---|---|---|
| 0 | `git init`（main），`.gitignore` / `.gitattributes` / `LICENSE` / `docs/`，初回コミット → GitHub に public 作成 → `dev` → Issue「Phase 1」→ `feature/phase1-table` | – | `chore: リポジトリ初期化` |
| a | `CMakeLists.txt` / `CMakePresets.json`，doctest と dr_libs を `third_party/` に導入（取得コミットとライセンスを `third_party/README.md` に記録），空の `main.cpp` とダミーテスト 1 件 | ダミー 1 件 | `chore(build): CMake 雛形と third_party を追加` |
| b | `audio/decode` + `tests/fixtures`（WAV / FLAC / MP3 生成） | D1〜D7 | `feat(audio): デコードを追加` |
| c | `audio/resample` | R1〜R9 | `feat(audio): リサンプラを追加` |
| d | `audio/quantize` | Q1〜Q7 | `feat(audio): 量子化と TPDF ディザを追加` |
| e | `beat/ir` | I1〜I6 | `feat(beat): IR と評価器を追加` |
| f | `beat/emit` | E1〜E8 | `feat(beat): js / c 方言の emit を追加` |
| g | `encode/table` + `cli/args` + `cli/commands` + `main.cpp` | T1〜T8，C1〜C9 | `feat(encode): table モードと CLI を追加` |

- ステップの間では止まらない．報告は最後にまとめて出す．
- a の直後に CI（GitHub Actions：MSVC / GCC / Clang）を入れ，以降の push を 3 コンパイラで確認する．g の後に README を書く．
- g の後：コード生成した音（リポジトリ外）で `out/demo-6bit.beat.txt` と `out/demo-8bit.beat.txt` を作り，貼り付け確認用のパスとして報告する．code-reviewer（sonnet）を 1 回かけてから `dev` 向けの PR を出す．Copilot レビューはロジック変更の PR なので 1 回依頼する．
- PR マージ後：Issue にコメントしてクローズ，`CLAUDE.md` のフェーズ表を「完了」に，ディレクトリ構成に `src/cli/` を追記（どちらも CLAUDE.md の編集なので，この計画の承認をもって承認済みとして扱う）．

## 7. タスク

共通事項：

- テストは §5 の ID，インターフェースは §2，式の形は §4 を参照する．
- 確認コマンドは §6 の 3 行．期待する出力は `[doctest] Status: SUCCESS!`（失敗確認のときは該当テストが FAILED）．
- 各ソースの先頭に `// SPDX-License-Identifier: GPL-3.0-or-later`．コメントは日本語．CLI のメッセージは英語．

### Task 1: CMake 雛形と third_party

**Files:** Create `CMakeLists.txt` `CMakePresets.json` `src/main.cpp` `src/audio/dr_libs_impl.cpp` `tests/test_main.cpp` `tests/test_smoke.cpp` `third_party/dr_libs/{dr_wav.h,dr_mp3.h,dr_flac.h,LICENSE}` `third_party/doctest/{doctest.h,LICENSE.txt}` `third_party/README.md`

**Interfaces:** Produces：ターゲット `w2b_dr_libs`（dr_libs の実装 TU．警告オプションなし．`DR_WAV_NO_STDIO` `DR_FLAC_NO_STDIO` `DR_MP3_NO_STDIO` を PUBLIC 定義）／`wav2beat_core`（静的 lib）／`wav2beat`（exe）／`wav2beat_tests`．

- [ ] dr_libs（master の現行コミット）と doctest（最新リリース）を取得して LICENSE と一緒に置き，`third_party/README.md` に URL・コミットハッシュ・ライセンス名を書く
- [ ] スモークテストを書く：`drwav_version_string()` `drflac_version_string()` `drmp3_version_string()` が空でない
- [ ] CMake とプリセットを書く（警告は `/W4 /WX /permissive- /utf-8` または `-Wall -Wextra -Wpedantic -Werror`．third_party は SYSTEM include）
- [ ] ビルドしてテスト通過を確認
- [ ] Commit：`chore(build): CMake 雛形と third_party を追加`

### Task 2: CI

**Files:** Create `.github/workflows/ci.yml`

- [ ] `windows-latest`（MSVC，Debug）／`ubuntu-latest`（g++，Release）／`ubuntu-latest`（clang++，Debug）のマトリクスで configure → build → ctest
- [ ] トリガは全ブランチの push と，フォークからの pull_request
- [ ] Commit：`ci: GitHub Actions で 3 コンパイラのビルドとテストを追加` → push → `gh run watch` で 3 ジョブ成功を確認

### Task 3: audio/decode

**Files:** Create `src/audio/decode.{hpp,cpp}` `tests/fixtures.{hpp,cpp}` `tests/test_decode.cpp`

**Interfaces:** Produces：`w2b::decode_file` `w2b::DecodedAudio` `w2b::SourceFormat` `w2b::to_utf8(path)`．フィクスチャ：`fx::sine` `fx::write_wav_pcm16` `fx::write_wav_f32` `fx::write_flac16` `fx::write_silent_mp3` `fx::TempDir`．

- [ ] フィクスチャと D1〜D7 を書く（実装は例外を投げるスタブ）→ 失敗を確認
- [ ] 実装：ファイル全体を読み込み，先頭バイトで形式を判定して dr_libs のメモリ API でデコード，平均でモノラル化
- [ ] 全テスト通過を確認
- [ ] Commit：`feat(audio): デコードを追加`

### Task 4: audio/resample

**Files:** Create `src/audio/resample.{hpp,cpp}` `tests/test_resample.cpp`

**Interfaces:** Produces：`w2b::resample(span<const float>, in_rate, out_rate)`．

- [ ] R1〜R9 を書く（スタブ）→ 失敗を確認
- [ ] 実装：§2 のパラメータ（80 dB，通過域 `0.9 f_n`，阻止域 `f_n`，位相ごとの係数を遅延計算）
- [ ] 全テスト通過を確認
- [ ] Commit：`feat(audio): リサンプラを追加`

### Task 5: audio/quantize

**Files:** Create `src/audio/quantize.{hpp,cpp}` `tests/test_quantize.cpp`

**Interfaces:** Produces：`w2b::quantize` `w2b::dequantize` `w2b::output_byte_of` `w2b::Dither`．

- [ ] Q1〜Q7 を書く（スタブ）→ 失敗を確認
- [ ] 実装：§2 の式．乱数は splitmix64 の固定シード
- [ ] 全テスト通過を確認
- [ ] Commit：`feat(audio): 量子化と TPDF ディザを追加`

### Task 6: beat/ir

**Files:** Create `src/beat/ir.{hpp,cpp}` `tests/test_ir.cpp`

**Interfaces:** Produces：`w2b::ir::{Op, Node, NodePtr, Program, constant, t, add, sub, mul, idiv, mod, shl, shr, lt, cond, index, eval, to_int32, output_byte}`．

- [ ] I1〜I6 を書く（スタブ）→ 失敗を確認
- [ ] 実装：§3 の表のとおり
- [ ] 全テスト通過を確認
- [ ] Commit：`feat(beat): IR と評価器を追加`

### Task 7: beat/emit

**Files:** Create `src/beat/emit.{hpp,cpp}` `tests/test_emit.cpp`．Modify `tests/fixtures.{hpp,cpp}`（リテラル抽出とエスケープ解除のヘルパ）

**Interfaces:** Consumes：Task 6 の `ir::Program`．Produces：`w2b::emit(const ir::Program&, Dialect)` `w2b::Dialect`．

- [ ] E1〜E8 を書く（スタブ）→ 失敗を確認
- [ ] 実装：§3 の括弧付け・テーブルの出し方，§4 のエスケープ
- [ ] 全テスト通過を確認
- [ ] Commit：`feat(beat): js / c 方言の emit を追加`

### Task 8: encode/table と CLI

**Files:** Create `src/encode/table.{hpp,cpp}` `src/cli/args.{hpp,cpp}` `src/cli/commands.{hpp,cpp}` `tests/test_table.cpp` `tests/test_cli.cpp`．Modify `src/main.cpp`

**Interfaces:** Consumes：Task 3〜7 の全関数．Produces：`w2b::pack6` `w2b::pack8` `w2b::build_table_program` `w2b::first_mismatch` `w2b::parse_args` `w2b::run_info` `w2b::run_encode`．

- [ ] T1〜T8 を書く（スタブ）→ 失敗を確認 → `encode/table` を実装 → 通過
- [ ] C1〜C9 を書く（スタブ）→ 失敗を確認 → `cli/args` `cli/commands` `main.cpp` を実装 → 通過
- [ ] 手元確認（リポジトリには入れない）：コード生成した WAV を `wav2beat encode` にかけ，js 式を `node` で全 `t` 評価して期待バイト列と一致することを見る．c 式は短いクリップを `cl` でコンパイルして照合する
- [ ] `out/demo-6bit.beat.txt` と `out/demo-8bit.beat.txt` を作る
- [ ] Commit：`feat(encode): table モードと CLI を追加`

### Task 9: README と CLAUDE.md の追記

**Files:** Create `README.md`．Modify `CLAUDE.md`（ディレクトリ構成に `src/cli/`，VS 2026，ライセンス）

- [ ] README をユーザーレベルのテンプレートに沿って書く（バッジは `yuuka-dev`，CI / GPL v3 / C++20．デモは実行例のみで音源は載せない）
- [ ] Commit：`docs: README を追加し CLAUDE.md の構成を更新`

## 8. 今回やらないこと

- `render`（Phase 2），`notes`（Phase 3），`evolve`（Phase 4）．
- `dev → main` のマージとリリース．
- 思いついた改善は `docs/TODO.md` に書いた（正規化オプションなど）．
