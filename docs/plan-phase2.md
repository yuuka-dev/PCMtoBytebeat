# Phase 2 実装計画：`render`

> **For agentic workers:** superpowers:executing-plans でこのセッション内に実装する（タスクごとのサブエージェントなし．最後にブランチ全体のレビューを 1 回）．
> 各タスクは「テストを書く → 失敗を確認 → 実装 → 全テスト通過 → コミット」．タスクの間で止まらない．
> 2026-11-28 承認済み（決定事項は既定案のとおり．`distill` は §8 の案 1）．

- **Goal**：式テキスト（`encode` が出したファイル）をパースして評価し，WAV に書き戻す．元音源を渡せば SNR を表示する．
- **Architecture**：`式テキスト → parse → IR（Phase 1 と同じ）→ 既存の評価器で t = 0..N-1 を評価 → 8bit WAV`．`--ref` があれば `decode → 範囲 → resample`（encode と同じ手順）で参照信号を作り，SNR を測る．
- **Tech Stack**：Phase 1 と同じ（C++20 / CMake / dr_libs / doctest）．依存の追加なし．
- **Spec**：`CLAUDE.md`（フェーズ表の Phase 2，「設計上の決めごと」）．Phase 1 の決定事項は `docs/plan-phase1.md`．

---

## 0. 決めること（既定案つき．違う所だけ言ってほしい）

| # | 論点 | 既定案 | 選ばなかった案 |
|---|---|---|---|
| D1 | パーサが受け付ける文法 | **`emit` が出す範囲だけ**（IR のノードは増やさない） | 手書きの Bytebeat も読めるように `& \| ^ ~`・比較・単項マイナスまで広げる（IR・評価器・emit にノードを足すことになる） |
| D2 | WAV の形式 | **8bit 符号なし PCM・モノラル**（プレイヤーが鳴らすバイト列そのまま．44 バイトのヘッダは自前で書く） | 16bit / float に変換して書く |
| D3 | 何サンプル書くか | **`--duration` ＞ 式の先頭が `t<N?…:…` なら N ＞ `--ref` の長さ ＞ どれも無ければエラー** | 常に `--duration` 必須 |
| D4 | SNR の測り方 | **ゲインとオフセットを最小二乗で合わせてから測る**（合わせた値も表示する） | 固定スケール `(b-128)/128` で測る |
| D5 | 評価の意味論 | **方言によらず JS 意味論**（既存の評価器をそのまま使う） | C 意味論の評価器を別に持つ |
| D6 | CLAUDE.md の構成に無いファイル | **`beat/parse.*` `render/render.*` `audio/wav_write.*` `audio/compare.*` を足す** | `commands.cpp` に全部書く |
| D7 | `encode` 実行時にテキストも照合するか | **今回はしない**（`parse(emit(p))` の往復はテストで確認する．実行時の照合は TODO に書く） | `encode` が毎回，出したテキストをパースし直して照合する |

理由の補足：

- **D1**：Phase 2 の目的は「出したテキストが本当に元の PCM を再生するか」をツール内で確かめること．`& | ^` などは Phase 3 / 4 で IR に足すときに，パーサにも同時に足す（演算子表に 1 行足す形にしておく）．先取りしない．
- **D2**：式の出力は 0〜255 のバイトで，WAV の 8bit PCM も符号なし・128 が無音．変換なしで書けるので，「WAV のデータ部 == プレイヤーの出力」をバイト単位で確認できる．
- **D3**：式テキストには長さの情報が無い．非ループの式は `t<N?…:128` の形なので N が取れる．`--loop` の式は無限に続くので，`--duration` か `--ref` が要る．先頭ガードの判定は `render` 側で IR の形を見るだけで，IR に専用の情報は足さない．
- **D4**：6bit の式は振幅が 124/128 倍になる（`x*31` で量子化して 4 倍するため）．固定スケールで測ると，このゲイン差だけで SNR が約 30 dB（`20·log10(32)`）で頭打ちになり，量子化の良し悪しが見えない．`--normalize` を使った式ではゲインがさらに違う．
- **D5**：Phase 1 が出す式は JS と C で値が一致する範囲に収まっている（plan-phase1 §3）．c 方言のテキストも同じ評価器で読める．手書きの C 式で意味がずれる構文（素の `/`）は，そもそもパーサが受け付けない．
  - `docs/TODO.md` の「c 方言のシフトと JS の差」は **Phase 3 / 4 の前**に決める事項で，Phase 2 では決めなくてよい（前回の報告で「Phase 2 の前に」と書いたのは誤り）．

## 1. 未指定なので解釈した点

| 項目 | 解釈 |
|---|---|
| SNR などの出力先 | stderr（`render` の成果物は WAV．それ以外の情報は stderr という CLI の決まりに合わせる） |
| `-o` | 必須．`-o -`（stdout に WAV）は受け付けない（Windows の stdout はテキストモードで，バイナリが壊れるため） |
| 式ファイルの読み方 | バイナリで全体を読む．先頭の UTF-8 BOM と，前後・トークン間の空白と改行は読み飛ばす．それ以外の非 ASCII はエラー |
| サンプルレート | 式テキストには入っていないので `--rate`（既定 8000）で指定する．`encode --rate` と同じ値を渡す |
| 参照信号の作り方 | `--ref` の音源を `--ref-start` 秒から切り出し，`--rate` にリサンプルする（`encode --start` と同じ処理）．`--normalize` の有無は D4 のゲイン合わせが吸収する |
| 長さが合わないとき | 短いほうに合わせて比較し，比較したサンプル数を表示する |
| 時間ずれ | 探さない（encode の経路に遅延は無い）．Phase 3 / 4 の近似式で必要になったらそのとき足す |
| サンプル数の上限 | 2^31 - 1（`t` の保証範囲と，WAV の 4 GiB 上限の内側） |
| 数値リテラル | 10 進の整数だけ．負数は `(-1)` の形（emit が出す形）だけ |
| 式の木の深さ | 上限 1000．超えたらパースエラー（評価器が再帰なので，スタックを使い切らないため） |

## 2. ファイルごとの責務

```
src/beat/parse.*          式テキスト → ir::Program．エラーは位置つきの ParseError            （D6）
src/render/render.*       ir::Program を t = 0..N-1 で評価してバイト列にする．先頭ガードの N を取る （D6）
src/audio/wav_write.*     バイト列 → 8bit PCM モノラルの WAV ファイル                         （D6）
src/audio/compare.*       参照信号と比較して SNR・ゲイン・オフセットを返す                     （D6）
src/cli/args.*            RenderOptions を追加．usage に render を追加
src/cli/commands.*        run_render を追加．select_range を encode / render で共用できる形にする
src/main.cpp              render の分岐を追加
tests/test_parse.cpp test_render.cpp test_compare.cpp   新規
tests/test_cli.cpp        render のケースを追加
```

インターフェース（名前空間 `w2b`）：

```cpp
// beat/parse.hpp
class ParseError : public std::runtime_error { using std::runtime_error::runtime_error; };
ir::Program parse_expression(std::string_view text);     // what() は 1 行："parse error at offset 123: expected ')'"

// render/render.hpp
std::vector<std::uint8_t> render_bytes(const ir::Program& program, std::uint64_t count);  // output_byte(eval(t))
std::optional<std::uint64_t> guarded_length(const ir::Program& program);                   // 根が t<N?a:b なら N

// audio/wav_write.hpp
void write_wav_u8(const std::filesystem::path& path, std::span<const std::uint8_t> samples, std::uint32_t sample_rate);

// audio/compare.hpp
struct Comparison { double snr_db; double gain; double offset; std::size_t count; };
Comparison compare(std::span<const float> reference, std::span<const float> test);

// cli/args.hpp
struct RenderOptions {
    std::filesystem::path input;                 // 式ファイル
    std::filesystem::path output;                // WAV
    std::uint32_t rate = 8000;
    std::optional<double> duration;              // 秒
    std::optional<std::filesystem::path> ref;    // 元音源
    double ref_start = 0.0;                      // 秒
};
using Command = std::variant<HelpOptions, InfoOptions, EncodeOptions, RenderOptions>;

// cli/commands.hpp
int run_render(const RenderOptions& o, std::ostream& out, std::ostream& err);
```

CLI：

```
wav2beat render <expr.txt> -o <out.wav> [--rate 8000] [--duration 秒] [--ref <音源>] [--ref-start 秒]
```

stderr の出力例：

```
expression: 8123 bytes, tables: 1
sample rate: 8000 Hz, samples: 8000, duration: 1.000 s
snr: 36.7 dB (gain 1.032, offset +0.000, compared 8000 samples)
note: evaluated with JavaScript semantics
```

## 3. 文法

```
program := { 名前 '=' 文字列 ',' } expr 終端
expr    := cond
cond    := lt [ '?' cond ':' cond ]
lt      := shift { '<' shift }
shift   := add { ('<<' | '>>') add }
add     := mul { ('+' | '-') mul }
mul     := primary { ('*' | '%') primary }
primary := 数値 | '(' '-' 数値 ')' | 't' | '(' expr ')' | idiv | index
idiv    := '(' mul '/' primary '|' '0' ')'
index   := table '.charCodeAt' '(' expr ')'  |  table '[' expr ']'
table   := 文字列 | 名前
```

- 二項演算子は左結合．優先順位は emit と同じ表を使う（`* %` ＞ `+ -` ＞ `<< >>` ＞ `<` ＞ `?:`）．
- **`/` と `|` は `(a/b|0)` の形でだけ受け付ける**（`IDiv` になる）．素の `t/2`，`(1+a/b|0)`，`(a/b|1)`，`t|1` はエラーにする．JS では浮動小数の計算になり，`IDiv` と意味が違うため．
- 方言は自動で判る（`.charCodeAt(` か `[`）．`--dialect` は付けない．1 つの式に両方が混ざっていても読める．
- 文字列：`"` で囲む．エスケープは `\\` `\"` `\?` の 3 つだけ（emit が出すもの）．それ以外の `\x` と，印字可能 ASCII（32〜126）以外の文字はエラー．トライグラフは解釈しない（emit は `??` の並びを出さない）．
- 名前：`[A-Za-z_][A-Za-z0-9_]*`．`t` は変数．先頭の `名前="…",` で定義した名前だけが table として使える．未定義・二重定義はエラー．
- 同じ中身の文字列リテラルは 1 つのテーブルにまとめる（c 方言 × 8bit はリテラルが 2 回出るため）．

## 4. SNR の定義

- 参照 `x[n]`：元音源を「デコード → モノラル → `--ref-start` から切り出し → `--rate` にリサンプル」した float．
- 式の出力 `y[n] = (バイト - 128) / 128`．
- `x ≈ g·y + o` となる `g`（ゲイン）と `o`（オフセット）を最小二乗で求める．
- `SNR = 10·log10( Σ(x - x̄)² / Σ(x - g·y - o)² )`（`x̄` は `x` の平均）．
- 端の扱い：
  - 誤差が 0 → `+inf`（表示は `inf`）．
  - 参照が無音か定数（分子が 0）→ NaN（表示は `n/a`）．
  - `y` が定数 → `g = 0`，`o = x̄`，SNR は 0 dB．
- 目安（振幅 0.9 のサイン．量子化雑音を一様とした計算値）：6bit は 36.7 dB，8bit は 48.9 dB．

## 5. テスト一覧（doctest）

**test_parse**

| ID | 内容 | 判定 |
|---|---|---|
| P1 | Phase 1 のゴールデン式（plan-phase1 T8 の 4 つ） | パースして評価したバイトが元のコードと一致 |
| P2 | 優先順位と結合 | `1+2*3`=7，`(1+2)*3`=9，`8-3-2`=3，`1<<2+1`=8，`7%4*2`=6，`1<2?3:4`=3，`0?1:0?2:3`=3，`(7/2\|0)`=3，`((9/2\|0)/2\|0)`=2，`5-(-1)`=6 |
| P3 | 全ノード種別を含む IR の往復（js / c） | `emit(parse(emit(p))) == emit(p)`．`t∈[0,300)` で評価値が一致 |
| P4 | table の往復：6 / 8bit × loop あり・なし × js / c，全値 + 端数あり | `first_mismatch(parse(emit(p)), codes, …)` が空 |
| P5 | 文字列：印字可能 95 文字すべて（js / c でエスケープしたもの） | テーブルの中身が元と一致 |
| P6 | 文字列のエラー：`\n`，閉じていない，制御文字，非 ASCII | `ParseError` |
| P7 | 先頭の代入：`s="AB",s.charCodeAt(t)+s.charCodeAt(t+1)`，`s` と `s1` | 評価値が一致．未定義の名前・二重定義は `ParseError` |
| P8 | 同じリテラルが 2 回（c 方言 × 8bit） | `tables.size() == 1` |
| P9 | 空白・改行・CRLF・末尾改行・先頭 BOM | 同じ IR になる |
| P10 | 文法エラー：空，`t+`，`(t`，`t t`，`t/2`，`(1+t/2\|0)`，`(t/2\|1)`，`t\|1`，`x`，`Math.sin(t)`，`99999999999999999999` | `ParseError`．メッセージは 1 行で `offset` を含む |
| P11 | 括弧 1 万重，`t+t+…` を 10 万項 | `ParseError`（落ちない） |
| P12 | 100 万文字のテーブルを含む式 | パースでき，先頭・末尾の評価値が合う |

**test_render**

| ID | 内容 | 判定 |
|---|---|---|
| W1 | `render_bytes`：式 `t`，400 サンプル | `t & 255` と一致 |
| W2 | `render_bytes`：6bit / 8bit の table 式 | `output_byte_of(code)` と一致．N 以降は 128 |
| W3 | `guarded_length` | `t<8000?…:128` → 8000．loop の式・`t`・`1<t?…`・N が 0 以下 → 空 |
| W4 | `write_wav_u8`：長さ 0，1（奇数），1000 | ファイルを生で読み，RIFF サイズ・fmt（PCM / 1ch / レート / 8bit / ブロック 1）・data サイズ・データ部・奇数長のパディングが正しい |
| W5 | `write_wav_u8` → `decode_file` | 形式 WAV，レート，フレーム数が一致 |
| W6 | 出力先ディレクトリが無い | 例外（メッセージにパス） |

**test_compare**

| ID | 内容 | 判定 |
|---|---|---|
| S1 | 同じ信号 | `snr_db` が `+inf`，gain 1，offset 0 |
| S2 | `y = 0.5x + 0.1` | `+inf` 扱い（十分大きい），gain 2 ± 1e-6，offset -0.2 ± 1e-6 |
| S3 | 振幅 0.5 の 997 Hz サイン + 振幅 0.005 の 1531 Hz サイン（1 秒） | 40.0 ± 0.1 dB |
| S4 | 参照が無音／`y` が定数／どちらも空 | NaN ／ 0 dB・gain 0 ／ NaN・count 0 |
| S5 | 長さが違う | 短いほうの長さで比較．`count` がその長さ |

**test_cli（追加分）**

| ID | 内容 | 判定 |
|---|---|---|
| RC1 | `render e.txt -o o.wav` | 既定値：8000 / duration なし / ref なし / ref_start 0 |
| RC2 | 不正な引数：入力なし，`-o` なし，`-o -`，`--rate 0`，`--duration 0`，`--ref` なしの `--ref-start`，未知オプション | `UsageError`，1 行 |
| RC3 | encode（997 Hz サイン・8000 Hz・1 秒）→ render．js / c × 6 / 8bit | WAV が 8000 サンプル．データ部が量子化コードの出力バイトと一致 |
| RC4 | RC3 に `--ref`（元の WAV） | 6bit は 36.7 ± 2 dB，8bit は 48.9 ± 2 dB．stderr に `snr:` の行 |
| RC5 | `--loop` の式 | `--duration` も `--ref` も無ければ終了コード 1 で 1 行．`--duration 2.5` → 20000 サンプル．`--ref` だけ → 参照の長さ |
| RC6 | 44100 Hz の音源を `encode --start 0.25 --duration 0.5` → `render --ref … --ref-start 0.25` | 4000 サンプルを比較．SNR が 30 dB 超（参照の作り方が encode と同じであることの確認） |
| RC7 | パースエラーの式／式ファイルが無い／出力先ディレクトリが無い／`--ref` が読めない | 終了コード 1 で 1 行 |
| RC8 | `--duration` が上限（2^31 - 1 サンプル）超 | 終了コード 1 で 1 行 |
| RC9 | stderr の内容 | 式のバイト数・テーブル数・レート・サンプル数・秒数が出る．`out` には何も出ない |

**テストで拾えない所（Review Focus）**

1. パーサと emit はどちらも自作なので，「JS の優先順位を両方が同じように誤解している」場合は往復テストでは見つからない．Phase 1 で `node` と `cl` による照合を 1 回やってあり（式の形は変えない），今回は P2 の手計算値で補う．
2. 書いた WAV が一般のプレイヤーで鳴るかは，人間が確認する（完了報告に WAV のパスを書く）．
3. c 方言のテキストを C として評価した結果は確認しない（D5）．
4. 実物の MP3 を `--ref` にした SNR は自動テストできない．手元で 1 回測って `docs/TODO.md` の観測メモに書く．
5. 2 MB 級の式（全曲 8bit）のパースと評価にかかる時間は，手元で 1 回測る（P12 は 100 万文字まで）．

## 6. ステップ

ビルドと確認のコマンドは plan-phase1 §6 と同じ．

| # | 内容 | 追加するテスト | コミット |
|---|---|---|---|
| 0 | Issue「Phase 2: render」を作る → `dev` から `feature/phase2-render` | – | – |
| 1 | `beat/parse` | P1〜P12 | `feat(beat): 式テキストのパーサを追加` |
| 2 | `render/render` + `audio/wav_write` | W1〜W6 | `feat(render): 式の評価と WAV 書き出しを追加` |
| 3 | `audio/compare` | S1〜S5 | `feat(audio): SNR の計算を追加` |
| 4 | `cli/args` + `cli/commands` + `main.cpp` | RC1〜RC9 | `feat(cli): render サブコマンドを追加` |
| 5 | README・`CLAUDE.md`（フェーズ表，構成，CLI）・`docs/TODO.md` の更新 | – | `docs: render の説明を追加` |

- ステップの間では止まらない．報告は最後にまとめて出す．
- 4 の後：`out/demo-6bit.beat.txt` と `out/demo-8bit.beat.txt` を `render` にかけ，`out/demo-6bit.render.wav` と `out/demo-8bit.render.wav` を作る（`--ref out/demo.wav` で SNR も出す）．聴いて確認するパスとして報告する．
- 5 の後：code-reviewer（sonnet）を 1 回 → `dev` 向けの PR．ロジック変更の PR なので Copilot レビューを 1 回依頼する．
- PR マージ後：Issue にコメントしてクローズ．`CLAUDE.md` の編集（フェーズ表を「完了」，構成に D6 の 4 つ，CLI に `render`）は，この計画の承認をもって承認済みとして扱う．
- `docs/TODO.md` の「emit したテキストを `node` で評価して照合する自動テスト」は，P3 / P4 で置き換わるので消す（Review Focus 1 の限界は残るので，その旨を 1 行残す）．

## 7. 今回やらないこと

- IR のノード追加（`& | ^ ~` など）と，手書きの Bytebeat 式の読み込み（D1）．
- `encode` 実行時のテキスト照合（D7）．
- 時間ずれの探索，聴感に基づく指標，スペクトル比較．
- `notes`（Phase 3），`evolve`（Phase 4）．
- `dev → main` のマージとリリース．

## 8. 範囲外：貼り付けられた `distill` の要求について

Phase 2 の依頼と一緒に，「シンセ蒸留・自動採譜エンジン（`distill`）」の要求文が貼られていた．**この計画には入れていない．** 理由と扱いの案を書く．

**入れなかった理由**

- Phase 2（`render`）とは別の機能で，規模は Phase 3（`notes`）を大きく広げたものに当たる．`CLAUDE.md` の「先のフェーズを勝手に先取りしない」「1 回の作業は 1 タスク」に従った．
- 要求文のままでは，`CLAUDE.md` の決めごとと食い違う点がある．着手するなら，先にどちらに合わせるかを決める必要がある．

| 要求文 | `CLAUDE.md` / 既存の構成 | 
|---|---|
| `src/beat_loader.*` など `src/` 直下に 5 クラス | `src/audio` `src/beat` `src/encode` に分ける．クラスではなく関数中心 |
| `BytebeatEmitter` が JS / C++ のコードを直接組み立てる | 式は必ず IR 経由で出す．文字列連結で組み立てない |
| 自前の FFT | FFT が必要になった時点で候補を示して相談する（自前実装はその答えの 1 つになりうる） |
| レポートを標準出力に出す | 成果物以外の情報は stderr |
| 実曲の式ファイルを変換して検証する | 市販曲・ゲーム音源をテストデータにしない（手元での確認には使える．リポジトリのテストはコード生成音で書く） |
| `winmm.lib` で再生する C++ ファイルを出す | c 方言は `main(t){for(;;t++)putchar(式);}` に貼れる式．別の出力形式を足すことになる |
| 「自己完結型 JS コード」 | 対象は Bytebeat モードの式（状態なし）．関数や初期化を持つ形なら Funcbeat で，対象外としている |
| `-Wall -Wextra` | `-Wall -Wextra -Wpedantic` + 警告はエラー |

**Phase 2 との関係（事実）**

- 要求文の `BeatLoader`（式ファイルから 6bit の PCM を取り出す）は，Phase 2 の `parse_expression` + `render_bytes` でそのまま得られる（8bit の式も読める）．Phase 2 が先にあれば，この部品は書かなくて済む．
- 評価指標（クロマ一致率）は，Phase 2 の「参照と比べて数値を出す」枠組みの隣に置ける．

**見込み（推測．未検証）**

- 出てくるのは「短いが近似の式」で，元の音色や細部は再現されない．8000 Hz・6bit の音から 3 声を自動採譜する精度は，やってみないと分からない．
- 16 分音符 1 つ分の窓で FFT をかけると周波数の刻みが粗く，低音域は半音を区別できない見込み（窓 800 サンプルなら刻みは 10 Hz．100 Hz 付近の半音は約 6 Hz）．ベースは別の方法（自己相関など）が要りそう．
- 要求文にある「ループ周期は約 646,550 サンプル」は確認していない．

**扱いの案**

1. （既定）Phase 2 を終えてから，Phase 3 を「`notes`」のままにするか「`distill`」に置き換えるかを決め，別の計画（`docs/plan-phase3.md`）を書く．
2. Phase 3 は `notes` のまま進め，`distill` は Phase 5 として後ろに置く．
3. Phase 2 より先に `distill` をやる（式ファイルの読み込みを `distill` 側で持つことになり，Phase 2 と重複する）．
