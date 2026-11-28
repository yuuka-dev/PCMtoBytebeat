# third_party

シングルヘッダのライブラリだけを同梱する．取得日は 2026-11-28．

| ライブラリ | ファイル | 取得元 | コミット | 版 | ライセンス |
|---|---|---|---|---|---|
| dr_libs | `dr_libs/dr_wav.h` | https://github.com/mackron/dr_libs | `dfbebc36e7a17a0f9511798c1bd77d96f0e74413` | v0.14.7 | Public Domain（Unlicense）または MIT No Attribution の選択 |
| dr_libs | `dr_libs/dr_mp3.h` | 同上 | 同上 | v0.7.5 | 同上 |
| dr_libs | `dr_libs/dr_flac.h` | 同上 | 同上 | v0.13.5 | 同上 |
| doctest | `doctest/doctest.h` | https://github.com/doctest/doctest | `2d0a9359a60c51affe2a9bebb1be1dca47868151`（v2.5.3） | 2.5.3 | MIT |

- ライセンス本文は `dr_libs/LICENSE` と `doctest/LICENSE.txt`．
- ヘッダは取得したままで，手を入れていない．更新するときは同じコミットから 3 ファイルをまとめて取り直し，この表を書き換える．
- doctest はテストにしか使わない（配布するバイナリには入らない）．
