# SPDX-License-Identifier: AGPL-3.0-only
#
# common: どのモジュール・アプリからも使う共通基盤。
# ユーティリティ、Result 型、SPSC キュー、横断的関心事のポート（Clock、Logger）を持つ。
# OS API や他モジュールには依存しない。
add_library(vocroz_common STATIC
  src/cli.cpp
  src/data_folder.cpp
  src/version_info.cpp)
add_library(vocroz::common ALIAS vocroz_common)
target_include_directories(vocroz_common PUBLIC include)
target_link_libraries(vocroz_common PRIVATE vocroz_version)
vocroz_set_warnings(vocroz_common)

# MSI のカスタムアクション（apps/updater の vocroz-uninstall-actions.dll）は、VC++ ランタイムの
# ない環境でも msiexec に読み込まれるので、CRT を静的にリンクする。/MD の vocroz_common とは
# 一緒にリンクできないため、その DLL が使う既定のデータフォルダの規則だけを静的な CRT で作り直す。
if(MSVC)
  add_library(vocroz_common_static_crt STATIC src/data_folder.cpp)
  target_include_directories(vocroz_common_static_crt PUBLIC include)
  set_target_properties(vocroz_common_static_crt PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  vocroz_set_warnings(vocroz_common_static_crt)
endif()

if(VOCROZ_BUILD_TESTS)
  # Clock と Logger のフェイク。他モジュールのテストからも
  # #include "fakes/fake_clock.h" の形で使えるよう、ヘッダーだけのターゲットとして公開する。
  add_library(vocroz_common_fakes INTERFACE)
  add_library(vocroz::common_fakes ALIAS vocroz_common_fakes)
  target_include_directories(vocroz_common_fakes INTERFACE tests)
  target_link_libraries(vocroz_common_fakes INTERFACE vocroz::common)

  vocroz_add_unit_test(common_tests
    tests/cli_test.cpp
    tests/data_folder_test.cpp
    tests/fakes_test.cpp
    tests/result_test.cpp
    tests/spsc_queue_test.cpp
    tests/steady_clock_test.cpp
    tests/version_info_test.cpp)
  target_link_libraries(common_tests PRIVATE vocroz::common vocroz::common_fakes vocroz_version)
endif()
