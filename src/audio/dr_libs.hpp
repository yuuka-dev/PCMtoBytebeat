// SPDX-License-Identifier: GPL-3.0-or-later
// dr_libs の宣言だけを取り込む．自前コードの警告設定（/W4 /WX）を
// third_party のヘッダに適用しないよう，MSVC では警告を一時的に切る．
// GCC / Clang は SYSTEM include（-isystem）で抑止される．
#pragma once

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif

#include "dr_wav.h"
#include "dr_flac.h"
#include "dr_mp3.h"

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
