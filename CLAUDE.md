# wav2beat（仮称）

音声ファイル（WAV / MP3 / FLAC）を Bytebeat の式（`t` の関数）に変換する C++ 製 CLI。

## このプロジェクトの前提（最初に読む）

- 「任意の音源を短い数式にする」ことは一般には不可能（最短の式を求める問題は計算不能で、ほとんどの音源には短い式が存在しない）。
- このツールが作るのは次のどちらか。混同しないこと。
  - **忠実だが長い式**：PCM を文字列リテラルに詰めて `t` で引く（table 方式）
  - **短いが近似の式**：音程列や探索で「それっぽく」再現する（distill / evolve 方式）
- 出力ターゲットは Dollchan 系プレイヤーの **Bytebeat モード**（出力 0〜255、範囲外はラップ、既定 8000 Hz）。Floatbeat / Funcbeat は対象外（やるなら別フェーズとして提案する）。

## フェーズ（上から順に。先のフェーズを勝手に先取りしない）

| Phase | サブコマンド | 内容 | 状態 |
|---|---|---|---|
| 1 | `encode --mode table` | デコード → モノラル化 → リサンプル → 量子化 → 文字列埋め込み式を出力 | 完了（2026-11-28。6bit / 8bit とも実プレイヤーで再生確認済み）。決定事項は `docs/plan-phase1.md` |
| 2 | `render` | 式テキストをパースして WAV に書き戻す。元音源との SNR を表示 | 完了（2026-11-28）。決定事項は `docs/plan-phase2.md` |
| 3 | `distill` | 採譜（3 声 + ノイズ）→ パターン辞書 → 4ch シンセの式 | 完了（2026-11-28。実曲 2 本で動作確認）。決定事項は `docs/plan-phase3.md`。声部の選び方とスタイル（`--style chiptune\|melody\|rhythm`）は 2026-12-02 に追加、`docs/plan-distill-styles.md` |
| 4 | `encode --mode evolve` | 式 IR に対する遺伝的プログラミング（実験。2秒以下のクリップ限定、収束は保証しない） | 未着手 |

フェーズ完了時にこの表の「状態」を更新する。

## 技術スタック

- C++20、CMake 3.20 以上。MSVC / GCC / Clang でビルドできること（手元は VS 2026、3 コンパイラは GitHub Actions で確認する）。
- VS 2026 のソリューションは `cmake --preset vs2026` で `build/vs2026/` に生成する（CMake 4.2 以上。コミットしない）。
- ライセンスは GPL-3.0-or-later。各ソースの先頭に `SPDX-License-Identifier: GPL-3.0-or-later` を入れる。
- 警告は `/W4` または `-Wall -Wextra -Wpedantic`、警告はエラー扱い。
- 依存はシングルヘッダのみ、`third_party/` に同梱し LICENSE ファイルも一緒に置く。
  - デコード：dr_libs（`dr_wav.h` / `dr_mp3.h` / `dr_flac.h`）
  - テスト：doctest
  - 導入時に各リポジトリの現行ライセンスを確認し、`third_party/README.md` に取得元 URL・コミットハッシュ・ライセンス名を記録する。
- リサンプラは自前実装（Kaiser 窓の windowed-sinc、ダウンサンプル時はアンチエイリアス LPF 込み）。外部ライブラリを足したくなったら、足す前に提案する。
- FFT は自前実装（`audio/fft`、基数 2）。決定は `docs/plan-phase3.md` の D3。

## ディレクトリ構成

```
CMakeLists.txt
src/
  main.cpp              エントリポイント（引数の受け取りとサブコマンド分岐のみ）
  cli/args.*            引数解析（テストできるよう main.cpp から分離）
  cli/menu.*            CUI メニュー。フォーム → 引数の列 → parse_args → run_*（決定事項は `docs/plan-menu.md`）
  cli/commands.*        info / encode / render / distill の実体。各モジュールをつなぐだけ
  audio/decode.*        dr_libs ラッパ。出力は float モノラル + サンプルレート
  audio/resample.*      windowed-sinc リサンプラ
  audio/normalize.*     量子化前のピーク正規化（`--normalize`）
  audio/wav_write.*     8bit 符号なし PCM モノラルの WAV 書き出し
  audio/compare.*       参照信号との SNR（ゲインとオフセットを合わせてから測る）
  audio/quantize.*      ビット深度削減、ディザ
  beat/ir.*             式の中間表現（AST）と評価器
  beat/emit.*           IR → 式テキスト（js / c 方言）
  beat/parse.*          式テキスト → IR（emit が出す文法の範囲）
  encode/table.*        Phase 1
  render/render.*       Phase 2。IR を評価して出力バイト列にする
  audio/fft.*           基数 2 の FFT、ハン窓をかけた振幅スペクトル
  tui/list_view.*       メニューの画面の部品（項目の一覧と編集。端末に触らない純粋なロジック）
  tui/terminal.*        端末のキー入力と描画（Windows はコンソール API、ほかは termios。自動テスト対象外）
  tui/text.*, key.hpp   UTF-8 の表示幅など、キーの型
  distill/score.*       Phase 3。楽譜の型、音程テーブル、参照シンセ
  distill/pattern.*     8 ステップ単位のパターン辞書
  distill/synth.*       楽譜 → IR。IR と参照シンセの照合
  distill/tempo.*       テンポとステップの位置の推定
  distill/analysis.*    音声 → ステップごとの特徴量（スタイルに共通。spectrum.* はステップごとのスペクトル）
  distill/key.*         調の推定、楽譜の濁りの目安
  distill/voices.*      特徴量 → 旋律・伴奏・低音の 3 本の流れ（動的計画法）
  distill/style.*       スタイルの差し替え口（特徴量 → 式・参照シンセ・報告の行）
  distill/transcribe.*  スタイル chiptune：3 本の流れ + ノイズ → 楽譜
  distill/melody.*      スタイル melody：旋律だけの 1 行式
  distill/rhythm.*      スタイル rhythm：打楽器とベースの式
  distill/pattern_ir.*  パターン辞書で鳴らす式の共通部品
  distill/chroma.*      クロマ一致率
  distill/loop.*        楽譜の繰り返し周期の検出
third_party/
tests/                  doctest。フィクスチャ音声はコードで生成する
docs/                   設計メモ・TODO（自由に作成してよい）
```

## 設計上の決めごと

### 式は必ず IR 経由で出す
- 文字列連結で式を組み立てない。`beat/ir` の AST を作り、`emit` がテキスト化する。
- 評価器は IR を直接評価する。Phase 1 の検証は「IR を全 `t` で評価した結果 == 量子化済み PCM」のビット一致で行う。
- Phase 4 の探索も同じ IR と評価器を使う前提なので、IR に Phase 1 専用のハックを入れない。

### 方言（`--dialect`）
- `js`：`"...".charCodeAt(i)` で文字列を引く。Dollchan 系プレイヤー向け。既定。
- `c` ：`"..."[i]` で引く。`main(t){for(;;t++)putchar(式);}` に貼れること。
- 両方言で意味がずれる構文に注意する。
  - 除算：JS は浮動小数、C は整数。整数除算が必要なら `(a/b|0)` の形で出す（C でも合法）。
  - ビット演算：JS は 32bit 符号付きに丸める。`t` が 2^31 を超える領域の挙動は保証しない（その旨を出力のコメントではなく CLI の stderr に出す）。
  - 負数の `>>` と `%` の符号。評価器は JS 方言の意味論に合わせ、C 方言で差が出る構文は emit しない。

### 文字列パッキング
- 基本は 6bit/サンプル、1 文字 1 サンプル。連続する印字可能 ASCII 64 文字の範囲を使い、復号は減算とスケールだけで済ませる。
- 8bit/サンプルは 3 サンプルを 4 文字に詰める方式（base64 相当）。復号式は状態を持たないこと（`t` だけから計算できること）。
- エスケープの罠：`\`、引用符、C 方言ではトライグラフ（`??x`）。emit 側で必ず処理し、テストで全 64 値・全 256 値の往復を確認する。
- ADPCM など前サンプルに依存する圧縮は使わない（Bytebeat モードは状態を持てない）。

### CLI
```
wav2beat info   <input>
wav2beat encode <input> -o <out.txt> [--mode table] [--rate 8000] [--bits 6|8]
                [--dialect js|c] [--start 秒] [--duration 秒] [--loop] [--dither none|tpdf] [--normalize]
wav2beat render <expr.txt> -o <out.wav> [--rate 8000] [--duration 秒] [--ref <元音源>] [--ref-start 秒]
wav2beat distill <input> -o <out.txt> [--style chiptune|melody|rhythm] [--rate 8000] [--dialect js|c]
                [--start 秒] [--duration 秒] [--bpm テンポ] [--loop] [--detect-loop] [--tolerance 0..8]
```
- 引数なし、`wav2beat <file>`、`wav2beat menu [file]` は CUI メニューを開く（標準入出力が端末のときだけ。そうでなければ引数エラー）。
- 式は `-o` のファイルへ（`-o -` で stdout）。それ以外の情報（モード、サンプルレート、式のバイト数、秒数）は stderr へ。
- 式が 1 MB を超えたら stderr に警告を出す（プレイヤーの URL 共有が壊れる可能性。上限値は未検証なので断定しない）。
- 目安：8000 Hz・6bit で約 8 KB/秒。
- `render` は 8bit の WAV を `-o` に書き、情報（サンプル数、SNR）は stderr に出す。長さは `--duration`、式の先頭の `t<N?…`、`--ref` の長さの順で決める。評価は方言によらず JS 意味論。
- `distill` は式を `-o` に、レポート（テンポ、ステップ数、式のバイト数、クロマ一致率、処理時間）を stderr に出す。出す前に「IR を全 `t` で評価した結果 == 楽譜を参照シンセで鳴らした結果」を照合する（どのスタイルでも）。
- `distill` にスタイルを足すときは、「特徴量 → 楽譜」「楽譜 → IR」「参照シンセ」を 1 つのモジュールに書き、`distill/style` に分岐を足す（`docs/plan-distill-styles.md` の §3）。
- 失敗時は非 0 で終了し、原因を 1 行で stderr に出す。

## テスト方針

- フィクスチャはコードで生成する（サイン波、スイープ、無音、DC、フルスケール矩形波）。音声ファイルをリポジトリに入れない。
- 最低限のテスト：
  - リサンプラ：1 kHz サインが 44100→8000 で周波数と振幅を保つ／5 kHz サインが 8000 Hz 化で十分減衰する
  - 量子化：全値域の往復
  - emit：エスケープが必要な全文字を含む入力
  - table：IR 評価結果と量子化 PCM のビット一致
- 実プレイヤーでの再生確認は人間がやる。完了報告に「貼り付けて確認する式ファイルのパス」を書く。

## 権利まわり

- `.gitignore` に `*.wav` `*.mp3` `*.flac` `*.ogg` と出力式ファイルを入れる。
- 市販曲・ゲーム音源などをテストデータやサンプルとしてリポジトリ・README・ドキュメントに含めない。README のデモは自作音かコード生成音で作る。

## 作業ルール

- git 管理下のファイルを、ユーザーの承認なしに編集・削除しない。`./docs` 配下の `.md` 作成は承認不要。
- 1 回の作業は 1 タスク。フェーズをまたぐ変更や、頼まれていないリファクタはしない。思いついた改善は `docs/TODO.md` に書いて、今はやらない。
- 仕様に抜けや矛盾があれば推測で埋めず、「〇〇が未指定なので △△ と解釈した」と明記する。判断が分かれる重要事項は 2〜4 択で確認する。
- 破壊的操作・取り消せない操作は、実行前にメッセージの冒頭 1 行で伝える。
- 作業の最後に必ず次を箇条書きで出す。
  - 変えたファイル
  - やっていないこと
  - 次に確認すべきこと
- 応答とドキュメントは日本語。識別子とコミットメッセージの種別プレフィックスは英語。