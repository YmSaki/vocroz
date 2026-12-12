# SPDX-License-Identifier: AGPL-3.0-only
#
# pa-plugin-host: アウトオブプロセスで動かす VST3 の処理のホスト（docs/adr/0063-plugin-out-of-process.md）。
# pa-engine がプラグインのインスタンス 1 つにつき 1 つ起動する。依頼の処理は vocroz::plugin_host の
# IsolatedHostService にあり、ここは制御メッセージのパイプ、JUCE のメッセージループ、処理のスレッドの
# MMCSS への登録だけを持つ。JUCE と Win32 を使うので、Windows で VOCROZ_WITH_JUCE が ON のときだけ作る。
if(VOCROZ_WITH_JUCE AND WIN32)
  vocroz_add_app(pa_plugin_host pa-plugin-host
    src/main.cpp
    src/launch_options.cpp
    src/composition_root.cpp
    src/win/stdio_message_pipe.cpp
    src/pa-plugin-host.manifest)
  target_include_directories(pa_plugin_host PRIVATE src)
  target_link_libraries(pa_plugin_host PRIVATE vocroz::plugin_host vocroz::win32_support)
  target_compile_definitions(pa_plugin_host PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()

# 引数のパースは JUCE を使わないので、Linux の CI でもテストする。
if(VOCROZ_BUILD_TESTS)
  vocroz_add_unit_test(pa_plugin_host_tests tests/launch_options_test.cpp src/launch_options.cpp)
  target_include_directories(pa_plugin_host_tests PRIVATE src)
  target_link_libraries(pa_plugin_host_tests PRIVATE vocroz::common)
endif()
