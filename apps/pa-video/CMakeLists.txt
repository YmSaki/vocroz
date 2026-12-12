# SPDX-License-Identifier: AGPL-3.0-only
#
# pa-video: pa-engine が起動して監視する映像の処理のプロセス（docs/adr/0046-video-architecture.md）。
# OS に依存しない部品（起動オプションのパースと、コントロールスレッドの仕事）は静的ライブラリ
# pa_video_core にまとめ、Linux でも単体テストする。コンポジションルートと Windows のアダプター
# （src/win/）は Windows のビルドだけに入れる。
# ソースの一覧は 1 行に 1 ファイルで書く（並行する WP の追記が衝突しにくいように）。
add_library(pa_video_core STATIC
  src/launch_options.cpp
  src/video_process_runtime.cpp
)
target_include_directories(pa_video_core PUBLIC src)
target_link_libraries(pa_video_core PUBLIC
  vocroz::video
  vocroz::control_protocol
  vocroz::common)
vocroz_set_warnings(pa_video_core)

vocroz_add_app(pa_video pa-video src/main.cpp)
target_link_libraries(pa_video PRIVATE pa_video_core)
if(WIN32)
  target_sources(pa_video PRIVATE
    src/composition_root.cpp
    src/win/video_io_devices.cpp
    src/win/win32_compose_thread.cpp
    src/win/win32_recorder_threads.cpp
    src/win/win32_shared_memory_view.cpp
    src/win/win32_stream_thread.cpp
    src/pa-video.manifest
  )
  target_compile_definitions(pa_video PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(pa_video PRIVATE
    vocroz::ipc
    vocroz::persistence
    vocroz::video_io
    vocroz::win32_support)
endif()

if(VOCROZ_BUILD_TESTS)
  vocroz_add_unit_test(pa_video_tests
    tests/launch_options_test.cpp
    tests/video_process_runtime_test.cpp
  )
  target_link_libraries(pa_video_tests PRIVATE
    pa_video_core
    vocroz::common_fakes
    vocroz::control_protocol_fakes
    vocroz::video_fakes)
endif()
