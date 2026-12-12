# SPDX-License-Identifier: AGPL-3.0-only
#
# plugin-host: JUCE による VST3 のスキャン、読み込み、処理（docs/adr/0009-beta-module-layout.md）。
# スキャン結果のスキーマ（pa-plugin-scanner との間のメッセージ）と、アウトオブプロセスの受け渡し
# （共有メモリの形、pa-engine 側の処理、ホスト側の処理。docs/adr/0063-plugin-out-of-process.md）は
# JUCE を使わないので、VOCROZ_WITH_JUCE が OFF でもビルドして Linux の CI でテストする。
add_library(vocroz_plugin_host STATIC
  src/detail/midi_budget.cpp
  src/detail/plugin_description_json.cpp
  src/detail/shared_object_name.cpp
  src/host_messages.cpp
  src/isolated_block_channel.cpp
  src/isolated_block_server.cpp
  src/isolated_host_client.cpp
  src/isolated_host_service.cpp
  src/isolated_plugin_instance.cpp
  src/isolated_plugin_loader.cpp
  src/isolated_plugin_processor.cpp
  src/isolating_editor_host.cpp
  src/plugin_file_finder.cpp
  src/scan_messages.cpp)
add_library(vocroz::plugin_host ALIAS vocroz_plugin_host)
target_include_directories(vocroz_plugin_host PUBLIC include PRIVATE src)
target_link_libraries(vocroz_plugin_host
  PUBLIC vocroz::audio_core vocroz::common vocroz::session
  PRIVATE nlohmann_json::nlohmann_json)
vocroz_set_warnings(vocroz_plugin_host)

# 名前付きの共有メモリと合図、ホストのプロセスの起動。Windows は製品の実装、それ以外は Linux の CI で
# プロセスをまたいで試すための POSIX の実装（製品には含めない）。
find_package(Threads REQUIRED)
target_link_libraries(vocroz_plugin_host PRIVATE Threads::Threads)
if(WIN32)
  target_sources(vocroz_plugin_host PRIVATE
    src/win/win32_host_launcher.cpp
    src/win/win32_shared_objects.cpp)
  set_source_files_properties(src/win/win32_host_launcher.cpp src/win/win32_shared_objects.cpp
    PROPERTIES COMPILE_DEFINITIONS "WIN32_LEAN_AND_MEAN;NOMINMAX")
else()
  target_sources(vocroz_plugin_host PRIVATE
    src/posix/posix_host_launcher.cpp
    src/posix/posix_shared_objects.cpp)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # 古い glibc では shm_open が librt にある。
    target_link_libraries(vocroz_plugin_host PRIVATE rt)
  endif()
endif()

if(VOCROZ_WITH_JUCE)
  target_sources(vocroz_plugin_host PRIVATE
    src/juce/juce_helper_plugin_scanner.cpp
    src/juce/juce_helper_scan.cpp
    src/juce/juce_plugin_description.cpp
    src/juce/juce_plugin_editor_host.cpp
    src/juce/juce_plugin_instance.cpp
    src/juce/juce_plugin_processor.cpp
    src/juce/juce_vst3_plugin_loader.cpp
    src/juce/juce_vst3_scanner.cpp)
  # JUCE のモジュールは vocroz::juce に 1 回だけコンパイルしたものを使う。plugin-host が自前で
  # コンパイルすると、MIDI 入力（device）やエディターのウィンドウと同じバイナリに入ったときに
  # シンボルが重複するため（docs/adr/0034-single-juce-target.md）。テストは src/juce/ の内部クラスを
  # JUCE の型で検証するので、ヘッダーと定義も利用側に見せる（PUBLIC）。
  target_link_libraries(vocroz_plugin_host PUBLIC vocroz::juce)
endif()

if(VOCROZ_BUILD_TESTS)
  # アウトオブプロセスの受け渡しのフェイク（合図と共有メモリ）。結合テストからも使う。
  add_library(vocroz_plugin_host_fakes INTERFACE)
  add_library(vocroz::plugin_host_fakes ALIAS vocroz_plugin_host_fakes)
  target_include_directories(vocroz_plugin_host_fakes INTERFACE tests)
  target_link_libraries(vocroz_plugin_host_fakes INTERFACE vocroz::plugin_host)

  vocroz_add_unit_test(plugin_host_tests
    tests/host_messages_test.cpp
    tests/isolated_block_channel_test.cpp
    tests/isolated_block_server_test.cpp
    tests/isolated_host_service_test.cpp
    tests/isolated_plugin_loader_test.cpp
    tests/isolated_plugin_processor_test.cpp
    tests/isolating_editor_host_test.cpp
    tests/midi_budget_test.cpp
    tests/plugin_file_finder_test.cpp
    tests/scan_messages_test.cpp
    tests/shared_object_name_test.cpp
    tests/shared_objects_test.cpp)
  target_include_directories(plugin_host_tests PRIVATE src)
  target_link_libraries(plugin_host_tests PRIVATE
    vocroz::plugin_host vocroz::plugin_host_fakes vocroz::audio_core_fakes vocroz::session_fakes)

  # 別プロセスのホストの代わりに、受け渡し口につないでゲインを掛ける、落ちる、止まる、などの
  # 振る舞いをする実行ファイル。プロセスをまたぐ試験（共有メモリと合図の実装、ホストの喪失）に使う。
  add_executable(fake_isolated_plugin_host tests/fake_isolated_plugin_host.cpp)
  target_link_libraries(fake_isolated_plugin_host PRIVATE
    vocroz::plugin_host vocroz::audio_core_fakes)
  vocroz_set_warnings(fake_isolated_plugin_host)
  add_dependencies(plugin_host_tests fake_isolated_plugin_host)
  target_compile_definitions(plugin_host_tests PRIVATE
    "VOCROZ_FAKE_ISOLATED_PLUGIN_HOST=\"$<TARGET_FILE:fake_isolated_plugin_host>\"")

  # pa-plugin-host の代わりに、本物と同じ IsolatedHostService にフェイクのローダーとエディターの
  # ホストを注入した実行ファイル。アウトオブプロセスのローダーをプロセスをまたいで試すために使う。
  add_executable(fake_plugin_host_service tests/fake_plugin_host_service.cpp)
  target_link_libraries(fake_plugin_host_service PRIVATE
    vocroz::plugin_host vocroz::audio_core_fakes vocroz::session_fakes)
  vocroz_set_warnings(fake_plugin_host_service)
  add_dependencies(plugin_host_tests fake_plugin_host_service)
  target_compile_definitions(plugin_host_tests PRIVATE
    "VOCROZ_FAKE_PLUGIN_HOST_SERVICE=\"$<TARGET_FILE:fake_plugin_host_service>\"")

  if(VOCROZ_WITH_JUCE)
    # スキャン用ヘルパーの代わりに、落ちる、止まる、壊れた出力を書く、などの振る舞いをする実行ファイル。
    add_executable(fake_plugin_scanner tests/fake_plugin_scanner.cpp)
    target_link_libraries(fake_plugin_scanner PRIVATE vocroz::plugin_host)

    target_sources(plugin_host_tests PRIVATE
      tests/juce_helper_plugin_scanner_test.cpp
      tests/juce_helper_scan_test.cpp
      tests/juce_plugin_editor_host_test.cpp
      tests/juce_plugin_instance_test.cpp
      tests/juce_plugin_processor_test.cpp)
    add_dependencies(plugin_host_tests fake_plugin_scanner)
    target_compile_definitions(plugin_host_tests PRIVATE
      "VOCROZ_FAKE_PLUGIN_SCANNER=\"$<TARGET_FILE:fake_plugin_scanner>\"")
  endif()
endif()

# 信頼境界のパーサーのファジング（cmake/Fuzzing.cmake）。スキャン結果のスキーマは JUCE を使わないので、
# VOCROZ_WITH_JUCE が OFF でもビルドする。
if(VOCROZ_BUILD_FUZZERS)
  vocroz_add_fuzzer(plugin_host_scan_messages_fuzz tests/fuzz/scan_messages_fuzz.cpp)
  target_link_libraries(plugin_host_scan_messages_fuzz PRIVATE vocroz::plugin_host)
  vocroz_add_fuzzer(plugin_host_host_messages_fuzz tests/fuzz/host_messages_fuzz.cpp)
  target_link_libraries(plugin_host_host_messages_fuzz PRIVATE vocroz::plugin_host)
endif()
