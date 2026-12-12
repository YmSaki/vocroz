# SPDX-License-Identifier: AGPL-3.0-only
#
# pa-updater: セッション終了後にだけ更新を適用する短命のプロセス（docs/adr/0013-installer-and-updater.md）。
# 更新の判断は vocroz::update にあり、ここは引数のパース、Windows のアダプター、組み立てだけを持つ。

# 配信先と公開鍵はビルド時に埋め込む。空のままのビルドは更新を確認せず、受け付けもしない。
set(VOCROZ_UPDATE_MANIFEST_URL "" CACHE STRING "更新マニフェストの HTTPS の URL")
set(VOCROZ_UPDATE_PUBLIC_KEY "" CACHE STRING "更新マニフェストの Ed25519 公開鍵（64 桁の小文字の 16 進数）")
set(VOCROZ_UPDATE_BACKUP_PUBLIC_KEY "" CACHE STRING
  "更新マニフェストの予備の Ed25519 公開鍵（64 桁の小文字の 16 進数）。空なら現用の鍵だけを信頼する")
# 予備の鍵は、現用の鍵を失ったり漏らしたりしたときの唯一の切り替えの手段になる
# （docs/adr/0065-update-signing-key-rotation.md）。打ち間違えた予備の鍵は実行時に「すべて拒否」に
# なるので、配る前に気付けるよう configure の時点で止める。
if(NOT VOCROZ_UPDATE_BACKUP_PUBLIC_KEY STREQUAL "")
  if(NOT VOCROZ_UPDATE_BACKUP_PUBLIC_KEY MATCHES "^[0-9a-f]+$" OR
     NOT VOCROZ_UPDATE_PUBLIC_KEY MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "VOCROZ_UPDATE_PUBLIC_KEY と VOCROZ_UPDATE_BACKUP_PUBLIC_KEY は 64 桁の小文字の 16 進数で指定します")
  endif()
  string(LENGTH "${VOCROZ_UPDATE_PUBLIC_KEY}" _vocroz_current_key_length)
  string(LENGTH "${VOCROZ_UPDATE_BACKUP_PUBLIC_KEY}" _vocroz_backup_key_length)
  if(NOT _vocroz_current_key_length EQUAL 64 OR NOT _vocroz_backup_key_length EQUAL 64)
    message(FATAL_ERROR "VOCROZ_UPDATE_PUBLIC_KEY と VOCROZ_UPDATE_BACKUP_PUBLIC_KEY は 64 桁の小文字の 16 進数で指定します")
  endif()
  if(VOCROZ_UPDATE_BACKUP_PUBLIC_KEY STREQUAL VOCROZ_UPDATE_PUBLIC_KEY)
    message(FATAL_ERROR "VOCROZ_UPDATE_BACKUP_PUBLIC_KEY には VOCROZ_UPDATE_PUBLIC_KEY と別の鍵を指定します")
  endif()
endif()
configure_file(src/update_config.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/update_config.h @ONLY)

vocroz_add_app(pa_updater pa-updater src/main.cpp src/launch_options.cpp)
target_include_directories(pa_updater PRIVATE src ${CMAKE_CURRENT_BINARY_DIR}/generated)
# persistence は設定ファイルの名前（vocroz/persistence/constants.h）を取るためだけに使う。
target_link_libraries(pa_updater PRIVATE vocroz::update vocroz::common vocroz::persistence vocroz_version)

if(WIN32)
  target_sources(pa_updater PRIVATE
    src/composition_root.cpp
    src/win/file_install_layout.cpp
    src/win/file_settings_backup.cpp
    src/win/known_paths.cpp
    src/win/mutex_session_monitor.cpp
    src/win/process_health_checker.cpp
    src/win/tar_staged_package.cpp
    src/win/win32_process.cpp
    src/win/win32_text.cpp
    src/win/winhttp_update_source.cpp
    src/win/wintrust_code_signature_verifier.cpp
    src/pa-updater.manifest)
  target_compile_definitions(pa_updater PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(pa_updater PRIVATE winhttp wintrust crypt32 shell32 ole32)
endif()

# vocroz-uninstall-actions.dll: アンインストールの前に、セッションの稼働中なら利用者に終了を確かめる
# MSI のカスタムアクション（docs/adr/0013-installer-and-updater.md）。セッションの判定は pa-updater と
# 同じアダプター（src/win/mutex_session_monitor）を使う。MSI のバイナリとして埋め込まれ、VC++ ランタイムの
# ない環境でも msiexec に読み込まれるので、CRT を静的にリンクし、モジュールも静的な CRT の版をリンクする。
# 利用者の PC には置かないので、既定の install には入れず、installer/build.ps1 がコンポーネントを指定して取り出す。
if(MSVC)
  add_library(vocroz_uninstall_actions SHARED
    src/uninstall_actions.cpp
    src/uninstall_actions.def
    src/win/install_dir_process_stopper.cpp
    src/win/known_paths.cpp
    src/win/msi_session.cpp
    src/win/msi_uninstall_prompt.cpp
    src/win/mutex_session_monitor.cpp
    src/win/win32_text.cpp)
  set_target_properties(vocroz_uninstall_actions PROPERTIES
    OUTPUT_NAME vocroz-uninstall-actions
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_include_directories(vocroz_uninstall_actions PRIVATE src)
  target_compile_definitions(vocroz_uninstall_actions PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(vocroz_uninstall_actions PRIVATE
    vocroz_update_static_crt vocroz_common_static_crt msi shell32 ole32)
  vocroz_set_warnings(vocroz_uninstall_actions)
  install(FILES $<TARGET_FILE:vocroz_uninstall_actions>
    DESTINATION .
    COMPONENT uninstall_actions
    EXCLUDE_FROM_ALL)
endif()

if(VOCROZ_BUILD_TESTS)
  # FileSettingsBackup は std::filesystem だけを使うので、Linux の CI でも単体テストする。
  vocroz_add_unit_test(pa_updater_tests
    tests/launch_options_test.cpp src/launch_options.cpp
    tests/file_settings_backup_test.cpp src/win/file_settings_backup.cpp)
  target_include_directories(pa_updater_tests PRIVATE src)
  target_link_libraries(pa_updater_tests PRIVATE vocroz::common vocroz::update vocroz::persistence)
endif()
