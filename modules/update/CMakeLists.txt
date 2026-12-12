# SPDX-License-Identifier: AGPL-3.0-only
#
# update: 更新マニフェストの検証、適用の判断、更新トランザクションとロールバックの判定、
# 現行版の選択（docs/adr/0013-installer-and-updater.md）。OS の API は呼ばない。
add_library(vocroz_update STATIC
  src/semantic_version.cpp
  src/manifest_verifier.cpp
  src/update_policy.cpp
  src/update_applier.cpp
  src/update_checker.cpp
  src/package_verification.cpp
  src/launch_selection.cpp
  src/session_lock.cpp
  src/update_monitor.cpp
  src/uninstall_guard.cpp
  src/state/update_state_machine.cpp
  src/wire/manifest_codec.cpp
  src/wire/install_pointer_codec.cpp
  src/detail/text_utils.cpp
  src/detail/sodium_init.cpp)
add_library(vocroz::update ALIAS vocroz_update)
target_include_directories(vocroz_update
  PUBLIC include
  PRIVATE src)
target_link_libraries(vocroz_update
  PUBLIC vocroz::common
  PRIVATE sodium)
vocroz_set_warnings(vocroz_update)

if(VOCROZ_BUILD_TESTS)
  # ポートのフェイク。remote-pa のテストからも #include "fakes/fake_updater_launcher.h" で使える。
  add_library(vocroz_update_fakes INTERFACE)
  add_library(vocroz::update_fakes ALIAS vocroz_update_fakes)
  target_include_directories(vocroz_update_fakes INTERFACE tests)
  target_link_libraries(vocroz_update_fakes INTERFACE vocroz::update)

  vocroz_add_unit_test(update_tests
    tests/semantic_version_test.cpp
    tests/manifest_verifier_test.cpp
    tests/update_policy_test.cpp
    tests/update_state_machine_test.cpp
    tests/update_applier_test.cpp
    tests/update_checker_test.cpp
    tests/install_pointer_test.cpp
    tests/launch_selection_test.cpp
    tests/session_lock_test.cpp
    tests/update_monitor_test.cpp
    tests/uninstall_guard_test.cpp)
  # 遷移表は src/ の非公開ヘッダーなので、テストからだけ src/ を参照する。
  # テストで署名を作るために libsodium を直接使う。
  target_include_directories(update_tests PRIVATE src tests)
  target_link_libraries(update_tests PRIVATE vocroz::update vocroz::common_fakes sodium)
endif()

# 信頼境界のパーサーのファジング（cmake/Fuzzing.cmake）。マニフェストの本文のパーサーは src/wire/ の
# 非公開ヘッダーなので src/ を、入力に署名するために tests/ のテスト用の鍵と libsodium を使う。
if(VOCROZ_BUILD_FUZZERS)
  vocroz_add_fuzzer(update_manifest_fuzz tests/fuzz/manifest_fuzz.cpp)
  target_include_directories(update_manifest_fuzz PRIVATE src tests)
  target_link_libraries(update_manifest_fuzz PRIVATE vocroz::update sodium)
  vocroz_add_fuzzer(update_install_pointer_fuzz tests/fuzz/install_pointer_fuzz.cpp)
  target_link_libraries(update_install_pointer_fuzz PRIVATE vocroz::update)
endif()

# MSI のカスタムアクション（apps/updater の vocroz-uninstall-actions.dll）は、VC++ ランタイムの
# ない環境でも msiexec に読み込まれるので、CRT を静的にリンクする。/MD の vocroz_update とは
# 一緒にリンクできないため、その DLL が使う部分だけを静的な CRT で作り直す。
if(MSVC)
  add_library(vocroz_update_static_crt STATIC
    src/session_lock.cpp
    src/uninstall_guard.cpp
    src/detail/text_utils.cpp)
  target_include_directories(vocroz_update_static_crt
    PUBLIC include
    PRIVATE src)
  set_target_properties(vocroz_update_static_crt PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  vocroz_set_warnings(vocroz_update_static_crt)
endif()
