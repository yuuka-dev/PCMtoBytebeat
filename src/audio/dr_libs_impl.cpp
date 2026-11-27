// SPDX-License-Identifier: GPL-3.0-or-later
// dr_libs（シングルヘッダ）の実装をこの TU だけに置く．
// 警告設定を付けないターゲット（w2b_dr_libs）でコンパイルする．
#define DR_WAV_IMPLEMENTATION
#define DR_FLAC_IMPLEMENTATION
#define DR_MP3_IMPLEMENTATION
#include "dr_wav.h"
#include "dr_flac.h"
#include "dr_mp3.h"
