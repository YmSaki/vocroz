# SPDX-License-Identifier: AGPL-3.0-only
#
# persistence: 設定のアトミックな保存とバックアップ、ログファイルへの出力とローテーション、
# マスキング済みの診断レポート、DPAPI による秘密情報の保護（アダプター、docs/adr/0027-persistence.md）、
# クラッシュダンプの書き出しと保持（Windows だけ、docs/adr/0008-runtime-behavior.md）。
# session の SettingsStore と SecretStore、common の Logger を実装する。
# nlohmann/json は実装の中だけで使い、公開ヘッダーには出さない。
add_library(vocroz_persistence STATIC
  src/atomic_file.cpp
  src/crash_dump_names.cpp
  src/crash_dump_retention.cpp
  src/detail/base64_utils.cpp
  src/detail/time_format.cpp
  src/diagnostic_report.cpp
  src/factories.cpp
  src/json_plugin_catalog_store.cpp
  src/json_settings_store.cpp
  src/plugin_catalog_codec.cpp
  src/plugin_state_codec.cpp
  src/rotating_file_logger.cpp
  src/secret_file_store.cpp
  src/secret_masker.cpp
  src/settings_codec.cpp
  src/settings_migration.cpp)
if(WIN32)
  target_sources(vocroz_persistence PRIVATE
    src/win/dpapi_data_protector.cpp
    src/win/dpapi_factories.cpp
    src/win/minidump_crash_handler.cpp
    src/win/win32_durable_io.cpp)
  target_compile_definitions(vocroz_persistence PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(vocroz_persistence PRIVATE crypt32 dbghelp)
else()
  # 製品は Windows だけだが、保存の規則を Linux の CI で単体テストするために POSIX の実装を使う。
  target_sources(vocroz_persistence PRIVATE src/posix/posix_durable_io.cpp)
endif()
add_library(vocroz::persistence ALIAS vocroz_persistence)
target_include_directories(vocroz_persistence
  PUBLIC include
  PRIVATE src)
target_link_libraries(vocroz_persistence
  PUBLIC vocroz::common vocroz::session
  PRIVATE nlohmann_json::nlohmann_json)
vocroz_set_warnings(vocroz_persistence)

if(VOCROZ_BUILD_TESTS)
  set(persistence_test_sources
    tests/atomic_file_test.cpp
    tests/base64_utils_test.cpp
    tests/crash_dump_names_test.cpp
    tests/crash_dump_retention_test.cpp
    tests/diagnostic_report_test.cpp
    tests/json_plugin_catalog_store_test.cpp
    tests/json_settings_store_test.cpp
    tests/plugin_catalog_codec_test.cpp
    tests/plugin_state_codec_test.cpp
    tests/rotating_file_logger_test.cpp
    tests/secret_file_store_test.cpp
    tests/secret_masker_test.cpp
    tests/settings_codec_test.cpp
    tests/settings_migration_test.cpp
    tests/time_format_test.cpp)
  if(WIN32)
    list(APPEND persistence_test_sources tests/dpapi_data_protector_test.cpp)
  endif()
  vocroz_add_unit_test(persistence_tests ${persistence_test_sources})
  # 単体テストは src/ の内部の型（AtomicFile、変換、マスキング）も直接確かめる。
  target_include_directories(persistence_tests PRIVATE src tests)
  target_link_libraries(persistence_tests PRIVATE
    vocroz::persistence
    vocroz::session_fakes
    vocroz::common_fakes
    # 移行関数のテストは nlohmann/json の値を直接作る（src/settings_migration.h）。
    nlohmann_json::nlohmann_json)
endif()

# 信頼境界のパーサーのファジング（cmake/Fuzzing.cmake）。単体テストと同じく src/ の内部の型も直接使う。
if(VOCROZ_BUILD_FUZZERS)
  vocroz_add_fuzzer(persistence_settings_fuzz tests/fuzz/settings_fuzz.cpp)
  target_include_directories(persistence_settings_fuzz PRIVATE src)
  # 移行関数の列（src/settings_migration.h）が nlohmann/json の型を使うので、直接リンクする。
  target_link_libraries(persistence_settings_fuzz PRIVATE vocroz::persistence
    nlohmann_json::nlohmann_json)
endif()
