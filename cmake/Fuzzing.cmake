# SPDX-License-Identifier: AGPL-3.0-only
#
# 信頼境界のパーサーのファジング（libFuzzer）。VOCROZ_BUILD_FUZZERS を ON にしたときだけ使う。
# ハーネスは対象モジュールの tests/fuzz/<対象>_fuzz.cpp に置き、そのモジュールの CMakeLists.txt から
# vocroz_add_fuzzer() で登録する。コーパスの種は tests/fuzz/corpus/<対象>/ に置く。
#
# ON にすると、この include より後に定義するターゲット（vocroz のモジュール、apps、tests）を
# AddressSanitizer、UndefinedBehaviorSanitizer、libFuzzer のカバレッジ計測付きでコンパイルする。
# 計測はパーサーの分岐を libFuzzer が辿るのに要るため、ハーネスだけでなくモジュールにも付ける。
# 製品のビルドには使わない専用のビルドディレクトリで ON にする（既定は OFF）。
# 外部ライブラリ（libopus、libsodium など）はこの include より前に定義するので計測しない。

option(VOCROZ_BUILD_FUZZERS "信頼境界のパーサーのファジングのハーネス（libFuzzer、Clang だけ）をビルドする" OFF)

if(VOCROZ_BUILD_FUZZERS)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR MSVC)
    message(FATAL_ERROR "VOCROZ_BUILD_FUZZERS には Clang（libFuzzer）が要ります。")
  endif()
  # -fno-sanitize-recover: UBSan の検出をログだけで流さず、クラッシュとして libFuzzer に報告させる。
  add_compile_options(-fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=all
    -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=address,undefined)
  # CI でまとめて回すためのターゲット。
  add_custom_target(vocroz_fuzzers)
endif()

# ハーネスの実行ファイルを作る。コーパスの種は tests/fuzz/corpus/<名前>/ を使い、
# <名前> は source のファイル名から末尾の _fuzz.cpp を除いたもの。
# 種だけを 1 回ずつ実行するテストを CTest に登録し（ラベル fuzz）、
# CI が回すハーネスと種の一覧を <ビルドディレクトリ>/fuzzers.txt に書く。
#   vocroz_add_fuzzer(<target> <source>)
function(vocroz_add_fuzzer target source)
  if(NOT VOCROZ_BUILD_FUZZERS)
    return()
  endif()
  get_filename_component(file_name "${source}" NAME)
  string(REGEX REPLACE "_fuzz\\.cpp$" "" corpus_name "${file_name}")
  set(corpus_dir "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/corpus/${corpus_name}")
  if(NOT IS_DIRECTORY "${corpus_dir}")
    message(FATAL_ERROR "${target} のコーパスの種がありません: ${corpus_dir}")
  endif()

  add_executable(${target} ${source})
  target_link_options(${target} PRIVATE -fsanitize=fuzzer)
  vocroz_set_warnings(${target})
  add_dependencies(vocroz_fuzzers ${target})
  add_test(NAME ${target} COMMAND ${target} -runs=0 "${corpus_dir}")
  set_tests_properties(${target} PROPERTIES LABELS fuzz)
  set_property(GLOBAL APPEND PROPERTY VOCROZ_FUZZERS "$<TARGET_FILE:${target}> ${corpus_dir}")
endfunction()

# すべてのハーネスを登録し終えてから、ハーネスと種の一覧（1 行に「実行ファイル 種のディレクトリ」）を書く。
function(vocroz_write_fuzzer_list)
  if(NOT VOCROZ_BUILD_FUZZERS)
    return()
  endif()
  get_property(fuzzers GLOBAL PROPERTY VOCROZ_FUZZERS)
  list(JOIN fuzzers "\n" content)
  file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/fuzzers.txt" CONTENT "${content}\n")
endfunction()
