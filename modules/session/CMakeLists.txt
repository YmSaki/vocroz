# SPDX-License-Identifier: AGPL-3.0-only
#
# session: 親機と子機のセッション管理（ドメイン）。状態機械、招待のパースと照合、承認と再接続、
# 参加者とチャンネルストリップの状態、コマンドの適用と認可、子機と親機の間の制御メッセージの形式。
# OS の API を呼ばず、外部 I/O（ミキサー、接続、ランデブーサーバー、設定、UI）はポート経由で使う。
add_library(vocroz_session STATIC
  src/client_midi_sender.cpp
  src/client_session.cpp
  src/detail/file_name_utils.cpp
  src/detail/midi_device_utils.cpp
  src/detail/text_utils.cpp
  src/external_output_book.cpp
  src/gain_sequence_gate.cpp
  src/host_command_handler.cpp
  src/host_context.cpp
  src/host_peer_handler.cpp
  src/host_session.cpp
  src/invite_book.cpp
  src/invite_code.cpp
  src/media_desk.cpp
  src/midi_timeline.cpp
  src/participant_registry.cpp
  src/peer_midi_inbox.cpp
  src/plugin_catalog.cpp
  src/request_deduplicator.cpp
  src/plugin_insert_book.cpp
  src/plugin_status_book.cpp
  src/routing_book.cpp
  src/routing_delay.cpp
  src/routing_validator.cpp
  src/unrequested_peer_book.cpp
  src/static_key_loader.cpp
  src/state/client_state_machine.cpp
  src/state/connection_state_machine.cpp
  src/state/output_device_state_machine.cpp
  src/state/session_state_machine.cpp
  src/video_desk.cpp
  src/video_output_desk.cpp
  src/video_recorder_desk.cpp
  src/wire/midi_message_codec.cpp
  src/wire/peer_message_codec.cpp)
add_library(vocroz::session ALIAS vocroz_session)
target_include_directories(vocroz_session
  PUBLIC include
  PRIVATE src)
target_link_libraries(vocroz_session
  PUBLIC vocroz::audio_core vocroz::common vocroz::control_protocol vocroz::transport vocroz::video)
vocroz_set_warnings(vocroz_session)

if(VOCROZ_BUILD_TESTS)
  # ポートのフェイク。persistence や network、apps のテストからも
  # #include "fakes/fake_settings_store.h" などの形で使える。
  add_library(vocroz_session_fakes INTERFACE)
  add_library(vocroz::session_fakes ALIAS vocroz_session_fakes)
  target_include_directories(vocroz_session_fakes INTERFACE tests)
  target_link_libraries(vocroz_session_fakes INTERFACE vocroz::session)

  vocroz_add_unit_test(session_tests
    tests/client_midi_sender_test.cpp
    tests/client_session_test.cpp
    tests/client_state_machine_test.cpp
    tests/connection_state_machine_test.cpp
    tests/file_name_utils_test.cpp
    tests/host_external_output_test.cpp
    tests/host_media_test.cpp
    tests/host_session_test.cpp
    tests/host_video_output_test.cpp
    tests/host_video_recording_test.cpp
    tests/host_video_test.cpp
    tests/invite_book_test.cpp
    tests/invite_code_test.cpp
    tests/gain_sequence_gate_test.cpp
    tests/midi_device_utils_test.cpp
    tests/midi_message_codec_test.cpp
    tests/midi_timeline_test.cpp
    tests/output_device_state_machine_test.cpp
    tests/participant_registry_test.cpp
    tests/peer_midi_inbox_test.cpp
    tests/plugin_catalog_test.cpp
    tests/peer_message_codec_test.cpp
    tests/request_deduplicator_test.cpp
    tests/plugin_insert_book_test.cpp
    tests/routing_book_test.cpp
    tests/routing_validator_test.cpp
    tests/session_state_machine_test.cpp
    tests/static_key_loader_test.cpp
    tests/text_utils_test.cpp
    tests/unrequested_peer_book_test.cpp)
  # 単体テストは src/ の内部の型（状態機械、制御メッセージの形式）も直接確かめる。
  target_include_directories(session_tests PRIVATE src)
  target_link_libraries(session_tests PRIVATE
    vocroz::session
    vocroz::session_fakes
    vocroz::audio_core_fakes
    vocroz::common_fakes)
endif()

# 信頼境界のパーサーのファジング（cmake/Fuzzing.cmake）。単体テストと同じく src/ の内部の型も直接使う。
if(VOCROZ_BUILD_FUZZERS)
  vocroz_add_fuzzer(session_peer_message_fuzz tests/fuzz/peer_message_fuzz.cpp)
  target_include_directories(session_peer_message_fuzz PRIVATE src)
  target_link_libraries(session_peer_message_fuzz PRIVATE vocroz::session)
  vocroz_add_fuzzer(session_invite_fuzz tests/fuzz/invite_fuzz.cpp)
  target_include_directories(session_invite_fuzz PRIVATE src)
  target_link_libraries(session_invite_fuzz PRIVATE vocroz::session)
endif()
