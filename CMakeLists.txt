cmake_minimum_required(VERSION 3.20)
project(wav2beat VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(WAV2BEAT_BUILD_TESTS "テストをビルドする" ON)

if(MSVC)
  # ソースは UTF-8（BOM なし）．日本語コメントを CP932 として読ませない．
  add_compile_options(/utf-8)
endif()

# 自前コード用の警告設定（警告はエラー扱い）．third_party の実装には付けない．
function(w2b_set_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4 /WX /permissive-)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endfunction()

# dr_libs の実装 TU．ファイル入出力は自前で行うので stdio 版 API は外す．
add_library(w2b_dr_libs STATIC src/audio/dr_libs_impl.cpp)
target_include_directories(w2b_dr_libs SYSTEM PUBLIC third_party/dr_libs)
target_compile_definitions(w2b_dr_libs PUBLIC DR_WAV_NO_STDIO DR_FLAC_NO_STDIO DR_MP3_NO_STDIO)

# 本体のロジック．exe とテストの両方がリンクする．
add_library(wav2beat_core STATIC
  src/audio/decode.cpp
  src/audio/resample.cpp
  src/audio/quantize.cpp
  src/audio/normalize.cpp
  src/audio/compare.cpp
  src/audio/fft.cpp
  src/audio/wav_write.cpp
  src/distill/analysis.cpp
  src/distill/chroma.cpp
  src/distill/key.cpp
  src/distill/loop.cpp
  src/distill/melody.cpp
  src/distill/pattern.cpp
  src/distill/pattern_ir.cpp
  src/distill/rhythm.cpp
  src/distill/score.cpp
  src/distill/spectrum.cpp
  src/distill/style.cpp
  src/distill/synth.cpp
  src/distill/tempo.cpp
  src/distill/transcribe.cpp
  src/distill/voices.cpp
  src/beat/ir.cpp
  src/beat/emit.cpp
  src/beat/parse.cpp
  src/encode/table.cpp
  src/render/render.cpp
  src/tui/list_view.cpp
  src/tui/terminal.cpp
  src/tui/text.cpp
  src/cli/args.cpp
  src/cli/commands.cpp
  src/cli/menu.cpp
)
target_include_directories(wav2beat_core PUBLIC src)
target_link_libraries(wav2beat_core PRIVATE w2b_dr_libs)
w2b_set_warnings(wav2beat_core)

add_executable(wav2beat src/main.cpp)
target_link_libraries(wav2beat PRIVATE wav2beat_core)
w2b_set_warnings(wav2beat)
set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT wav2beat)

if(WAV2BEAT_BUILD_TESTS)
  enable_testing()
  add_executable(wav2beat_tests
    tests/test_main.cpp
    tests/fixtures.cpp
    tests/distill_fixtures.cpp
    tests/test_smoke.cpp
    tests/test_decode.cpp
    tests/test_resample.cpp
    tests/test_quantize.cpp
    tests/test_normalize.cpp
    tests/test_compare.cpp
    tests/test_fft.cpp
    tests/test_distill_chroma.cpp
    tests/test_distill_cli.cpp
    tests/test_distill_melody.cpp
    tests/test_distill_pattern.cpp
    tests/test_distill_rhythm.cpp
    tests/test_distill_score.cpp
    tests/test_distill_synth.cpp
    tests/test_distill_tempo.cpp
    tests/test_distill_transcribe.cpp
    tests/test_distill_voices.cpp
    tests/test_ir.cpp
    tests/test_emit.cpp
    tests/test_parse.cpp
    tests/test_table.cpp
    tests/test_render.cpp
    tests/test_cli.cpp
    tests/test_menu.cpp
    tests/test_tui.cpp
  )
  target_include_directories(wav2beat_tests PRIVATE tests)
  target_include_directories(wav2beat_tests SYSTEM PRIVATE third_party/doctest)
  target_link_libraries(wav2beat_tests PRIVATE wav2beat_core w2b_dr_libs)
  w2b_set_warnings(wav2beat_tests)
  add_test(NAME wav2beat_tests COMMAND wav2beat_tests)
endif()
