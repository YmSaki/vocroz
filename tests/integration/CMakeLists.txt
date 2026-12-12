# SPDX-License-Identifier: AGPL-3.0-only
#
# 結合テスト。モジュールの部品を製品と同じ順序で組み立て、シミュレーションのネットワーク越しに動かす。
# すべて仮想時刻で動くので、実時間を待たず、OS もデバイスも要らない（Linux の CI で回す）。
vocroz_add_unit_test(integration_tests
  admission_flood_test.cpp
  client_inputs_test.cpp
  client_midi_test.cpp
  control_faults_test.cpp
  ensemble_test.cpp
  latency_test.cpp
  media_faults_test.cpp
  plugin_isolation_test.cpp
  video_recording_av_sync_test.cpp)
# 録画の A/V 同期の結合テストは、録画（video）とそのフェイク、A/V 同期の計測（tests/tools）を使う。
# 子機の MIDI の結合テストは、親機の音源の代わりに audio-core のフェイクの VSTi を使う。
# アウトオブプロセスのプラグインの結合テストは、plugin-host の受け渡しとそのフェイクを使う。
target_link_libraries(integration_tests PRIVATE vocroz::test_harness vocroz::video_fakes
                                                vocroz::audio_core_fakes vocroz_av_sync
                                                vocroz::plugin_host_fakes)
