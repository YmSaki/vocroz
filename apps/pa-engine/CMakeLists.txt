# SPDX-License-Identifier: AGPL-3.0-only
#
# pa-engine: 親機の音声エンジン（docs/adr/0028-engine-assembly.md）。
# OS に依存しない組み立ての部品（コントロールループ、ミキサーとルーティングのグラフ、UI との
# やり取り、自動終了の規則）は静的ライブラリ pa_engine_core にまとめ、Linux でも単体テストする。
# コンポジションルートと Windows のアダプター（src/win/）は Windows のビルドだけに入れる。

set(VOCROZ_RENDEZVOUS_URL "" CACHE STRING "招待 URL の基点にするランデブーサーバーの HTTPS の URL")
configure_file(src/engine_config.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/engine_config.h @ONLY)

add_library(pa_engine_core STATIC
  src/control_loop.cpp
  src/crypto_secure_random.cpp
  src/device_loss_relay.cpp
  src/device_midi_inputs.cpp
  src/device_midi_relay.cpp
  src/disk_io_worker.cpp
  src/engine_activity.cpp
  src/engine_media_player.cpp
  src/engine_midi_inputs.cpp
  src/engine_mixer.cpp
  src/engine_output_devices.cpp
  src/engine_plugin_rack.cpp
  src/engine_recorder.cpp
  src/external_output_driver.cpp
  src/external_stream_worker.cpp
  src/filesystem_media_library.cpp
  src/host_key_loader.cpp
  src/host_peer_links.cpp
  src/host_port_mapping.cpp
  src/host_rendezvous_driver.cpp
  src/invite_result_relay.cpp
  src/launch_options.cpp
  src/mixer_graph_builder.cpp
  src/network_external_socket_opener.cpp
  src/offline_rendezvous_client.cpp
  src/peer_receive_path.cpp
  src/peer_receive_relay.cpp
  src/playout_source.cpp
  src/plugin_scan_worker.cpp
  src/port_mapping_worker.cpp
  src/previous_exit.cpp
  src/rendezvous_id_tap.cpp
  src/run_record_file.cpp
  src/session_peer_events.cpp
  src/stderr_logger.cpp
  src/thread_peer_send_scheduler.cpp
  src/ui_event_publisher.cpp
  src/ui_message_receiver.cpp
  src/unclean_exit_notice.cpp
  src/video_process_supervisor.cpp
  src/video_recording_files.cpp)
target_include_directories(pa_engine_core PUBLIC src ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(pa_engine_core PUBLIC
  vocroz::network
  vocroz::persistence
  vocroz::session
  vocroz::video
  vocroz::transport
  vocroz::audio_core
  vocroz::control_protocol
  vocroz::common)
vocroz_set_warnings(pa_engine_core)

vocroz_add_app(pa_engine pa-engine src/main.cpp)
target_link_libraries(pa_engine PRIVATE pa_engine_core)
if(WIN32)
  target_sources(pa_engine PRIVATE
    src/composition_root.cpp
    src/win/console_stop_signal.cpp
    src/win/execution_state_sleep_inhibitor.cpp
    src/win/known_paths.cpp
    src/win/qpc_performance_counter.cpp
    src/win/win32_named_mutex.cpp
    src/win/win32_shared_memory.cpp
    src/win/win32_video_process_launcher.cpp
    src/pa-engine.manifest)
  target_compile_definitions(pa_engine PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_link_libraries(pa_engine PRIVATE
    vocroz::ipc
    vocroz::device
    vocroz::persistence
    vocroz::update
    shell32
    ole32)
  # 映像のプロセスは pa-engine.exe と同じフォルダから起動する（docs/adr/0046-video-architecture.md）。
  add_dependencies(pa_engine pa_video)
  if(VOCROZ_WITH_JUCE)
    # MIDI デバイスの入力と挿入のプラグインのため、JUCE のメッセージスレッドを 1 本持つ
    # （docs/adr/0039-pa-engine-juce-message-thread.md、docs/adr/0042-plugin-insert.md）。
    # 録音の書き出しと再生の読み込みも JUCE を使う（docs/adr/0043-recording-and-media-player.md）。
    target_sources(pa_engine PRIVATE src/juce/juce_message_thread.cpp)
    target_compile_definitions(pa_engine PRIVATE VOCROZ_PA_ENGINE_HAS_JUCE)
    target_link_libraries(pa_engine PRIVATE vocroz::plugin_host vocroz::media vocroz::juce)
    # スキャン用ヘルパーは pa-engine.exe と同じフォルダから起動する。
    add_dependencies(pa_engine pa_plugin_scanner)
  endif()
endif()

if(VOCROZ_BUILD_TESTS)
  vocroz_add_unit_test(pa_engine_tests
    tests/control_loop_test.cpp
    tests/device_loss_relay_test.cpp
    tests/device_midi_inputs_test.cpp
    tests/device_midi_relay_test.cpp
    tests/disk_io_worker_test.cpp
    tests/engine_activity_test.cpp
    tests/engine_media_player_test.cpp
    tests/engine_midi_inputs_test.cpp
    tests/engine_mixer_test.cpp
    tests/engine_output_devices_test.cpp
    tests/engine_plugin_rack_test.cpp
    tests/engine_recorder_test.cpp
    tests/external_output_driver_test.cpp
    tests/filesystem_media_library_test.cpp
    tests/host_key_loader_test.cpp
    tests/host_peer_links_test.cpp
    tests/host_port_mapping_test.cpp
    tests/host_rendezvous_driver_test.cpp
    tests/invite_result_relay_test.cpp
    tests/launch_options_test.cpp
    tests/mixer_graph_builder_test.cpp
    tests/network_external_socket_opener_test.cpp
    tests/offline_rendezvous_client_test.cpp
    tests/peer_receive_relay_test.cpp
    tests/plugin_scan_worker_test.cpp
    tests/port_mapping_worker_test.cpp
    tests/previous_exit_test.cpp
    tests/rendezvous_id_tap_test.cpp
    tests/run_record_file_test.cpp
    tests/thread_peer_send_scheduler_test.cpp
    tests/ui_event_publisher_test.cpp
    tests/ui_message_receiver_test.cpp
    tests/unclean_exit_notice_test.cpp
    tests/video_process_failure_test.cpp
    tests/video_process_supervisor_test.cpp
    tests/video_recording_files_test.cpp)
  target_link_libraries(pa_engine_tests PRIVATE
    pa_engine_core
    vocroz::audio_core_fakes
    vocroz::common_fakes
    vocroz::control_protocol_fakes
    vocroz::session_fakes
    vocroz::transport_fakes
    vocroz::video_fakes)
  # network のフェイク（FakeUdpEndpoint）はターゲットにまとめられていないので、ディレクトリを参照する。
  target_include_directories(pa_engine_tests PRIVATE ${PROJECT_SOURCE_DIR}/modules/network/tests)

  # 起動のスモークテスト。pa-engine.exe を別プロセスで起動し、名前付きパイプでつなぐ。
  if(WIN32)
    vocroz_add_unit_test(pa_engine_smoke_tests tests/engine_smoke_test.cpp)
    target_compile_definitions(pa_engine_smoke_tests PRIVATE
      WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
    target_link_libraries(pa_engine_smoke_tests PRIVATE
      vocroz::ipc
      vocroz::control_protocol
      vocroz::common_fakes)
    # テストはテストの実行ファイルと同じディレクトリの pa-engine.exe を起動する。
    add_dependencies(pa_engine_smoke_tests pa_engine)

    # 映像のプロセスの結合テスト。本物の pa-video.exe を起動し、落としても固めても音声が
    # 止まらないことを確かめる（docs/adr/0046-video-architecture.md）。
    vocroz_add_unit_test(pa_engine_video_process_tests
      tests/video_process_test.cpp
      src/win/qpc_performance_counter.cpp
      src/win/win32_shared_memory.cpp
      src/win/win32_video_process_launcher.cpp)
    target_compile_definitions(pa_engine_video_process_tests PRIVATE
      WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE
      VOCROZ_PA_VIDEO_EXE=L"$<TARGET_FILE:pa_video>")
    target_link_libraries(pa_engine_video_process_tests PRIVATE
      pa_engine_core
      vocroz::ipc
      vocroz::audio_core_fakes
      vocroz::common_fakes)
    add_dependencies(pa_engine_video_process_tests pa_video)
  endif()
endif()
