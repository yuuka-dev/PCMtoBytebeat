# wav2beat

[![CI](https://github.com/yuuka-dev/PCMtoBytebeat/actions/workflows/ci.yml/badge.svg)](https://github.com/yuuka-dev/PCMtoBytebeat/actions/workflows/ci.yml)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](https://www.gnu.org/licenses/gpl-3.0)
[![C++](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](https://en.cppreference.com/w/cpp/20)

> **一言で説明**：音声ファイル（WAV / MP3 / FLAC）を Bytebeat の式（`t` の関数）に変換する C++ 製 CLI．

```console
$ wav2beat encode demo.wav -o out/demo.beat.txt
mode: table, dialect: js, bits: 6, dither: none, loop: off
sample rate: 8000 Hz, samples: 32000, duration: 4.000 s
expression: 32034 bytes
verify: ok (IR output matches the quantized PCM for every t)
note: behavior for t >= 2^31 is not guaranteed

$ head -c 60 out/demo.beat.txt
t<32000?"CCDDEFFGGFFEEDDCCBA@><:876679<@EJNRUVVUSQNKHFDCA?=;
```

## 概要

### なぜ作ったのか

手元の音を Bytebeat プレイヤーで鳴らせる「式」にするため．

先に書いておくと，**任意の音源を短い数式にすることは一般にはできない**（最短の式を求める問題は計算不能で，ほとんどの音源には短い式が存在しない）．このツールが作るのは次のどちらかで，今あるのは前者だけ．

| 種類 | 中身 | 状態 |
|---|---|---|
| 忠実だが長い式 | PCM を文字列リテラルに詰めて `t` で引く（table 方式） | 実装済み |
| 短いが近似の式 | 採譜して，音程パターンの辞書 + 4ch シンセの式にする（distill 方式） | 実装済み |
| 〃 | 式を探索して「それっぽく」再現する（evolve 方式） | 未着手 |

## 主な機能

- WAV / MP3 / FLAC を読み，モノラル化 → リサンプル → 量子化して式にする
- 出力は [Dollchan 系プレイヤー](https://dollchan.net/bytebeat/) の **Bytebeat モード**（出力 0〜255，既定 8000 Hz）向け
- 方言は 2 つ：`js`（`"…".charCodeAt(i)`）と `c`（`"…"[i]`．`main(t){for(;;t++)putchar(式);}` に貼れる）
- 6bit（1 文字 = 1 サンプル）と 8bit（4 文字 = 3 サンプル）
- 式は状態を持たない（`t` だけから計算できる）
- 出力する前に毎回，式を全 `t` で評価して量子化済み PCM とビット一致することを確かめる
- `--start` / `--duration` での切り出し，`--loop`，TPDF ディザ
- `--normalize`：量子化の前にピークをフルスケールに合わせる（音量の小さい音源でノイズが減る）
- `render`：式テキストを読んで 8bit の WAV に書き戻す．元音源を渡すと SNR を表示する
- CUI メニュー：引数なしで起動すると，矢印キーで機能と設定を選んで実行できる
- `distill`：音声を採譜して，3 声（矩形波 2 + 三角波）+ ノイズの短い式にする（近似．元の音色は再現しない）

## 技術スタック

| カテゴリ | 技術 |
|---|---|
| 言語 | C++20 |
| ビルド | CMake 3.20 以上（VS 2026 のソリューション生成は 4.2 以上） |
| コンパイラ | MSVC / GCC / Clang（警告はエラー扱い） |
| デコード | [dr_libs](https://github.com/mackron/dr_libs)（`dr_wav` / `dr_mp3` / `dr_flac`） |
| リサンプル | 自前実装（Kaiser 窓の windowed-sinc，阻止域 80 dB） |
| FFT | 自前実装（基数 2．`distill` の採譜に使う） |
| テスト | [doctest](https://github.com/doctest/doctest) |
| CI | GitHub Actions（windows-msvc / ubuntu-gcc / ubuntu-clang） |

依存はシングルヘッダだけで，`third_party/` に同梱している（取得元とライセンスは [third_party/README.md](third_party/README.md)）．

## アーキテクチャ

```
音声ファイル
   │  audio/decode     dr_libs でデコードし，平均でモノラル化
   ▼
float モノラル
   │  audio/resample   windowed-sinc（ダウンサンプル時は LPF を兼ねる）
   │  audio/quantize   6bit / 8bit，TPDF ディザ
   ▼
コード列（0〜63 または 0〜255）
   │  encode/table     文字列に詰めて IR（AST）を組む
   ▼
beat/ir の式  ──  評価器で全 t を計算し，コード列と照合
   │  beat/emit        括弧付け・エスケープをして js / c のテキストにする
   ▼
式テキスト
```

`render` は逆向きにたどる：

```
式テキスト
   │  beat/parse       encode が出す文法を読んで IR に戻す
   ▼
beat/ir の式
   │  render/render    t = 0..N-1 を評価して出力バイトにする
   │  audio/wav_write  8bit 符号なし PCM の WAV に書く
   │  audio/compare    元音源と比べて SNR を出す（--ref を付けたとき）
   ▼
WAV
```

`distill` は採譜してからシンセの式を組む：

```
音声ファイル
   │  audio/decode，audio/resample（encode と同じ）
   ▼
float モノラル（8000 Hz）
   │  distill/tempo       音の立ち上がりからテンポとステップ（16 分音符）の位置を求める
   │  distill/transcribe  ステップごとのスペクトル（audio/fft）から，低音 1 音・上の 2 声・ノイズを取る
   │  distill/loop        楽譜の繰り返しを探す（--detect-loop）
   ▼
楽譜（3 声 + ノイズ，ステップごとの音程と 4 段階の音量）
   │  distill/pattern     8 ステップ単位のパターン辞書と並び順に分ける
   │  distill/synth       辞書を引いて矩形波・三角波・ノイズを鳴らす IR を組む
   ▼
beat/ir の式  ──  評価器で全 t を計算し，参照シンセ（distill/score）の出力と照合
   │  beat/emit
   ▼
式テキスト
```

- 式は必ず IR 経由で出す（文字列連結で組み立てない）．
- 評価器は JS の意味論に合わせ，JS と C で意味がずれる構文は出さない（除算は `(a/b|0)` の形だけ）．

設計上の決定と式の形の詳細は [docs/plan-phase1.md](docs/plan-phase1.md)（encode），[docs/plan-phase2.md](docs/plan-phase2.md)（render），[docs/plan-phase3.md](docs/plan-phase3.md)（distill）を参照．

## はじめ方

### 前提条件

- CMake 3.20 以上と C++20 対応のコンパイラ
- Windows：Visual Studio 2026（同梱の CMake 4.2 以上を使う）
- Linux / macOS：GCC または Clang

### セットアップ

Windows（Developer PowerShell for VS 2026）：

```powershell
cmake --preset vs2026                        # build/vs2026/wav2beat.slnx を生成
cmake --build --preset vs2026-release        # build/vs2026/Release/wav2beat.exe
```

生成された `build/vs2026/wav2beat.slnx` を Visual Studio で開いてもよい（スタートアッププロジェクトは `wav2beat`）．

Linux / macOS：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel               # build/wav2beat
```

### テスト/カバレッジ

```powershell
cmake --build --preset vs2026-debug
ctest --preset vs2026-debug
```

```bash
ctest --test-dir build --output-on-failure
```

テスト用の音声はすべてコードで生成する（サイン波，DC，矩形波，最小の FLAC エンコーダ，無音の MP3 フレーム）．カバレッジの計測は未設定．

## デモ

**ライブデモ**：なし（CLI のため）．出力した式は [Dollchan Bytebeat Composer](https://dollchan.net/bytebeat/) に貼って再生する．

### メニューで使う

引数なしで起動すると，メニューが開く．exe に音声ファイルをドラッグ & ドロップしても開く（そのファイルが入力に入る）．

```
wav2beat - 音声を Bytebeat の式にする

> 短い式にする（distill．チップチューン風の近似）
  忠実な式にする（encode．波形をそのまま詰める．長い）
  式を WAV に書き戻す（render）
  音声ファイルの情報を見る（info）
  終了

↑↓: 選ぶ  Enter: 決定  Esc: 終了
```

- 機能を選ぶと設定の画面になる．↑↓ で項目を選び，Enter で編集・切り替え，「実行」で動かす．
- 入力ファイルの欄では，そのままパスを打つか，ファイルを端末にドロップする．出力ファイルの名前は自動で入る（変えてもよい）．
- 画面の下に「同じことをするコマンド」が出るので，コマンドラインでの書き方もそこで分かる．
- 開き方は 3 つ：`wav2beat`（引数なし），`wav2beat <ファイル>`，`wav2beat menu [ファイル]`．
- パイプや CI など，端末でない所から引数なしで呼んだ場合は，メニューを開かずにエラーで終わる．

### 使い方

```
wav2beat                              （メニューを開く）
wav2beat info   <input>
wav2beat encode <input> -o <out.txt> [--mode table] [--rate 8000] [--bits 6|8]
                [--dialect js|c] [--start 秒] [--duration 秒] [--loop] [--dither none|tpdf]
                [--normalize]
wav2beat render <expr.txt> -o <out.wav> [--rate 8000] [--duration 秒] [--ref <元音源>] [--ref-start 秒]
wav2beat distill <input> -o <out.txt> [--rate 8000] [--dialect js|c] [--start 秒] [--duration 秒]
                [--bpm テンポ] [--loop] [--detect-loop] [--tolerance 0..8]
```

| 操作 | コマンド |
|---|---|
| 音量の小さい音源を全段に広げてから変換する | `wav2beat encode input.mp3 -o out/a.beat.txt --normalize` |
| 入力の情報を見る | `wav2beat info input.flac` |
| 6bit の式にする（既定） | `wav2beat encode input.wav -o out/a.beat.txt` |
| 8bit にする | `wav2beat encode input.wav -o out/a.beat.txt --bits 8` |
| 10 秒目から 5 秒ぶんをループさせる | `wav2beat encode input.mp3 -o out/a.beat.txt --start 10 --duration 5 --loop` |
| C 方言で stdout に出す | `wav2beat encode input.wav -o - --dialect c` |
| 式を WAV に書き戻す | `wav2beat render out/a.beat.txt -o out/a.wav` |
| 書き戻して元音源との SNR を見る | `wav2beat render out/a.beat.txt -o out/a.wav --ref input.wav` |
| ループする式を 10 秒ぶん書き戻す | `wav2beat render out/loop.beat.txt -o out/loop.wav --duration 10` |
| 採譜して短い式にする | `wav2beat distill input.mp3 -o out/short.beat.txt` |
| 繰り返しを見つけて 1 周分だけをループさせる | `wav2beat distill input.mp3 -o out/short.beat.txt --detect-loop` |
| 似たパターンをまとめてさらに短くする | `wav2beat distill input.mp3 -o out/short.beat.txt --tolerance 2` |
| テンポを指定する | `wav2beat distill input.mp3 -o out/short.beat.txt --bpm 140` |

- 式は `-o` のファイルへ（`-o -` で stdout），それ以外の情報は stderr へ出る．
- 失敗時は 0 以外で終了し，原因を 1 行で stderr に出す（1 = 実行時エラー，2 = 引数エラー）．

### 書き戻して確かめる

```console
$ wav2beat render out/demo-6bit.beat.txt -o out/demo-6bit.wav --ref demo.wav
expression: 32034 bytes, tables: 1
sample rate: 8000 Hz, samples: 32000, duration: 4.000 s (length from the t<N guard)
snr: 28.6 dB (gain 1.030, offset +0.000, compared 32000 samples)
note: evaluated with JavaScript semantics
```

- 書き出す WAV は 8bit 符号なし PCM・モノラルで，データ部はプレイヤーが鳴らすバイト列そのもの．
- 長さは `--duration`，式の先頭の `t<N?…`，`--ref` の長さの順で決める．`--loop` の式は `--duration` か `--ref` が要る．
- SNR は，音量と直流のずれを最小二乗で合わせてから測る（6bit の式は振幅が 124/128 倍になるため）．同じ音源なら 8bit は 6bit より約 12 dB 高くなる．
- `encode` で `--rate` や `--start` を指定した式は，`render` にも同じ値を `--rate` と `--ref-start` で渡す．

### 短い近似の式にする（distill）

```console
$ wav2beat distill tune.wav -o out/tune.beat.txt
mode: distill, dialect: js, loop: off
sample rate: 8000 Hz, tempo: 120.01 BPM (estimated; use --bpm to override), tick: 1000 samples, steps: 64, duration: 8.000 s
patterns: notes 8 / 8 / 4, levels 14 (changed 0 steps)
expression: 1461 bytes (table mode at 6 bits would be about 64000 bytes)
verify: ok (IR output matches the synthesized score for every t)
chroma match: 98.9 % (64 steps)
time: 0.1 s
note: this is an approximation; tuning error is at most 8 cents
```

（`tune.wav` はテスト用に書いた 8 秒の曲をこのツールのシンセで鳴らしたもの．）

- 出るのは「楽譜を 4 チャンネルのシンセで鳴らす式」で，元の波形や音色は再現しない．チップチューン風の音になる．
- 入力は 16 分音符（1 拍 = 4 ステップ）の格子で区切る．テンポは 90〜180 BPM の範囲で推定し，結果を stderr に出す．違っていたら `--bpm` で指定する．
- 各ステップで取るのは，低音 1 音（C2〜G3）と，その上の強い 2 音（C3〜B6），打楽器らしい雑音の立ち上がり．音量は 4 段階．
- 式の長さは曲の長さと繰り返しの多さで決まる．手元で試した 195 秒の曲では，そのままで約 12 KB，`--detect-loop` で約 7 KB，`--tolerance 2` で約 6 KB だった（table 方式の 6bit なら約 1.56 MB）．
- `chroma match` は，ステップごとの「12 の音名の強さ」が元の音声とどれだけ似ているかの目安（オクターブと音色の違いは見ない）．高ければよい採譜とは限らない．
- `--loop` の式を `render` で WAV にするときは `--duration` が要る．`render --ref` の SNR は，この式では意味のある値にならない（波形を再現しないため）．

### プレイヤーで鳴らす

1. <https://dollchan.net/bytebeat/> を開き，モードを **Bytebeat**，サンプルレートを **8000 Hz** にする（`--rate` を変えたらその値に合わせる）．
2. 出力ファイルの中身をそのままエディタに貼る．

### 式の形とサイズ

| | 式（`N` はサンプル数） | サイズの目安（8000 Hz） |
|---|---|---|
| 6bit / js | `t<N?"…".charCodeAt(t)-35<<2:128` | 約 8.1 KB/秒 |
| 6bit / c | `t<N?"…"[t]-35<<2:128` | 約 8.1 KB/秒 |
| 8bit / js | `s="…",t<N?s.charCodeAt(t+(t/3\|0))*64+s.charCodeAt(t+(t/3\|0)+1)-2275>>4-t%3*2:128` | 約 10.8 KB/秒 |
| 8bit / c | `t<N?"…"[t+(t/3\|0)]*64+"…"[t+(t/3\|0)+1]-2275>>4-t%3*2:128` | 約 21.7 KB/秒 |

（表の `\|` は Markdown の都合で，実際の式は `|`．）

### 制限

- 式が 1 MiB を超えると警告を出す（プレイヤーの URL 共有が壊れる可能性がある．上限値は未検証）．
- `t` が 2^31 を超える領域の動作は保証しない．
- c 方言の 8bit は同じ文字列リテラルを 2 回含む（式だけでは変数を宣言できないため）．
- c 方言は GCC / Clang を想定している．文字列リテラル長に上限のあるコンパイラ（MSVC など）では，長い式がコンパイルできない可能性がある（未検証）．
- `render` が読めるのは `encode` が出す文法だけ（`& | ^` などを使う手書きの Bytebeat 式は読めない）．評価は方言によらず JS の意味論で行う．
- `distill` はテンポが一定の曲だけを想定している．3 連符やスウィング，4 声以上の和音，ビブラートの大きい音は取りこぼす．
- `distill` の c 方言は，同じテーブルを参照の回数だけ書くので js より長い．
- Floatbeat / Funcbeat は対象外．

## ライセンス

[GPL-3.0-or-later](LICENSE)．

`third_party/` のライブラリはそれぞれのライセンスに従う（dr_libs：Public Domain または MIT No Attribution，doctest：MIT）．

市販曲やゲーム音源などの音声ファイルは，このリポジトリに含めていない．
