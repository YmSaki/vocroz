# SPDX-License-Identifier: AGPL-3.0-only
#
# 試験ツール。製品には含めず、インストーラーにも入れない。

# 端から端までの遅延の計測（仮想時刻で動くので OS に依存しない）。
add_executable(vocroz-latency latency/main.cpp)
target_link_libraries(vocroz-latency PRIVATE vocroz::test_harness)
vocroz_set_warnings(vocroz-latency)

# 実ソケットの UDP 障害注入プロキシ。POSIX のソケットで書いているので Linux だけでビルドする。
# Windows の実機確認では WSL か、Linux の機械を経路の途中に置いて使う（tests/README.md）。
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_library(vocroz_udp_fault_proxy STATIC udp-fault-proxy/udp_fault_proxy.cpp)
  target_include_directories(vocroz_udp_fault_proxy PUBLIC udp-fault-proxy)
  target_link_libraries(vocroz_udp_fault_proxy PUBLIC vocroz::netsim)
  vocroz_set_warnings(vocroz_udp_fault_proxy)

  add_executable(vocroz-udp-fault-proxy udp-fault-proxy/main.cpp)
  target_link_libraries(vocroz-udp-fault-proxy PRIVATE vocroz_udp_fault_proxy)
  vocroz_set_warnings(vocroz-udp-fault-proxy)

  vocroz_add_unit_test(udp_fault_proxy_tests udp-fault-proxy/udp_fault_proxy_test.cpp)
  target_link_libraries(udp_fault_proxy_tests PRIVATE vocroz_udp_fault_proxy)
endif()

# A/V 同期の試験パターンの発生とずれの計測（Issue #144）。
# 標準ライブラリだけで書いているので、Windows と Linux の両方でビルドする。
add_library(vocroz_av_sync STATIC
  av-sync/av_sync_pattern.cpp
  av-sync/av_sync_detector.cpp
  av-sync/wav_file.cpp
  av-sync/y4m_file.cpp
  av-sync/av_sync_measurement.cpp
  av-sync/mp4_timeline.cpp)
target_include_directories(vocroz_av_sync PUBLIC av-sync)
# 録画ファイル（fragmented MP4）の読み取りは video の読み手を使う（形式の知識を 1 か所に保つ）。
target_link_libraries(vocroz_av_sync PUBLIC vocroz::common vocroz::video)
vocroz_set_warnings(vocroz_av_sync)

add_executable(vocroz-av-sync av-sync/main.cpp)
target_link_libraries(vocroz-av-sync PRIVATE vocroz_av_sync)
vocroz_set_warnings(vocroz-av-sync)

vocroz_add_unit_test(av_sync_tests
  av-sync/av_sync_pattern_test.cpp
  av-sync/av_sync_detector_test.cpp
  av-sync/wav_file_test.cpp
  av-sync/y4m_file_test.cpp
  av-sync/av_sync_measurement_test.cpp
  av-sync/mp4_timeline_test.cpp)
target_link_libraries(av_sync_tests PRIVATE vocroz_av_sync)

# アウトオブプロセスのプラグインの受け渡し（共有メモリと合図）の往復と取りこぼしの計測
# （docs/adr/0063-plugin-out-of-process.md、docs/testing/plugin-out-of-process.md）。
# 製品と同じ受け渡しの部品と OS の実装を使うので、Windows の実機でも同じ手順で計れる。
add_executable(vocroz-plugin-ipc-latency plugin-ipc-latency/main.cpp)
target_link_libraries(vocroz-plugin-ipc-latency PRIVATE vocroz::plugin_host)
vocroz_set_warnings(vocroz-plugin-ipc-latency)

# 落ちる、止まる、遅延を報告する試験用の VST3（Issue #170）。製品とインストーラーには含めない。
# 設定ファイルのパーサーは JUCE を使わないので、Windows と Linux の両方でテストする。
add_library(vocroz_bad_plugin_config STATIC vocroz-bad-plugin/bad_plugin_config.cpp)
target_include_directories(vocroz_bad_plugin_config PUBLIC vocroz-bad-plugin)
vocroz_set_warnings(vocroz_bad_plugin_config)

vocroz_add_unit_test(bad_plugin_config_tests vocroz-bad-plugin/bad_plugin_config_test.cpp)
target_link_libraries(bad_plugin_config_tests PRIVATE vocroz_bad_plugin_config)

# プラグインは Windows の実機確認で使うので、Windows で JUCE を使うビルドのときだけ作る。
# JUCE のモジュールはプラグイン用の定義（VST3 のクライアント）でコンパイルし直す必要があるため、
# 製品の vocroz::juce はリンクせず、このターゲットだけで JUCE のモジュールをコンパイルする。
# 成果物は build/tests/tools/vocroz_bad_plugin_artefacts/<構成>/VST3/vocroz-bad-plugin.vst3。
if(VOCROZ_WITH_JUCE AND WIN32)
  juce_add_plugin(vocroz_bad_plugin
    PRODUCT_NAME "vocroz-bad-plugin"
    COMPANY_NAME "VOCROZ"
    PLUGIN_MANUFACTURER_CODE Vcrz
    PLUGIN_CODE Vbad
    FORMATS VST3
    VST3_CATEGORIES Fx
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    # 試験機の VST3 フォルダへは手で置く（docs/testing/bad-plugin.md）。ビルドで勝手に入れない。
    COPY_PLUGIN_AFTER_BUILD FALSE)
  set(_vocroz_bad_plugin_sources
    vocroz-bad-plugin/bad_plugin_processor.cpp
    vocroz-bad-plugin/bad_plugin_faults.cpp
    vocroz-bad-plugin/bundle_config.cpp)
  target_sources(vocroz_bad_plugin PRIVATE ${_vocroz_bad_plugin_sources})
  # JUCE のモジュールのソースも同じターゲットでコンパイルされるので、厳しめの警告は自前のソースだけに付ける。
  set_source_files_properties(${_vocroz_bad_plugin_sources} PROPERTIES COMPILE_OPTIONS "/W4")
  unset(_vocroz_bad_plugin_sources)
  target_compile_options(vocroz_bad_plugin PRIVATE /utf-8)
  target_compile_definitions(vocroz_bad_plugin PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    # VST2 の SDK を使わないので、VST2 の置き換えの ID を作らない。
    JUCE_VST3_CAN_REPLACE_VST2=0)
  # windows.h を直接読むのは bundle_config.cpp だけ。JUCE のソースには影響させない。
  set_source_files_properties(vocroz-bad-plugin/bundle_config.cpp PROPERTIES
    COMPILE_DEFINITIONS "WIN32_LEAN_AND_MEAN;NOMINMAX")
  target_link_libraries(vocroz_bad_plugin
    PRIVATE
      vocroz_bad_plugin_config
      juce::juce_audio_processors
    PUBLIC
      juce::juce_recommended_config_flags)
endif()
