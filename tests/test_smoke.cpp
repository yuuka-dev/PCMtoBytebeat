// SPDX-License-Identifier: GPL-3.0-or-later
// third_party の導入確認．dr_libs の 3 ライブラリがリンクできること．
#include "doctest.h"

#include <string>

#include "audio/dr_libs.hpp"

TEST_CASE("smoke: dr_libs の 3 ライブラリがリンクされている") {
    CHECK_FALSE(std::string(drwav_version_string()).empty());
    CHECK_FALSE(std::string(drflac_version_string()).empty());
    CHECK_FALSE(std::string(drmp3_version_string()).empty());
}
