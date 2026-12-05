# SPDX-License-Identifier: AGPL-3.0-only
#
# win32-support: 複数のアダプターが同じ知識として使う Win32 のヘルパー（COM の初期化、
# CoTaskMem とハンドルの RAII、MMCSS への登録）。ポートは実装しない
# （docs/adr/0047-win32-support-module.md）。
# Win32 の API しか持たず、OS に依存しない判断もないので、Windows でだけビルドする。
if(NOT WIN32)
  return()
endif()

add_library(vocroz_win32_support STATIC
  src/win/com_utils.cpp
  src/win/mmcss_registration.cpp)
add_library(vocroz::win32_support ALIAS vocroz_win32_support)
target_include_directories(vocroz_win32_support
  PUBLIC include
  PRIVATE src)
target_link_libraries(vocroz_win32_support PUBLIC vocroz::common)
target_compile_definitions(vocroz_win32_support PRIVATE NOMINMAX UNICODE _UNICODE)
# ole32: COM、avrt: MMCSS（AvSetMmThreadCharacteristics）。
# 公開ヘッダーのインライン関数が CoTaskMemFree を呼ぶので、ole32 は利用側にも伝える。
target_link_libraries(vocroz_win32_support PUBLIC ole32 PRIVATE avrt)
vocroz_set_warnings(vocroz_win32_support)

if(VOCROZ_BUILD_TESTS)
  vocroz_add_unit_test(win32_support_tests
    tests/com_utils_test.cpp
    tests/mmcss_registration_test.cpp)
  target_compile_definitions(win32_support_tests PRIVATE NOMINMAX UNICODE _UNICODE)
  target_link_libraries(win32_support_tests PRIVATE vocroz::win32_support)
endif()
