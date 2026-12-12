# SPDX-License-Identifier: AGPL-3.0-only
#
# video: 映像のドメイン（docs/adr/0046-video-architecture.md）。ソース、レイヤー、シーンの値型と
# 編集の規則、合成の幾何計算、ソースの喪失、サンプルクロックへの写像、フレームを捨てる規則と、
# キャプチャ、合成、エンコード、録画ファイル、外部出力のポートを持つ。
# pa-engine と pa-video の間で共有する、録画と外部出力の音声のリング（AudioFeedRing）と、
# 制御のパイプのメッセージ（src/wire/link_message_codec）と、録画のファイル（fragmented MP4）の
# 書き出しと読み取り（src/wire/fmp4_writer、fmp4_reader）と、外部出力の MPEG-TS の多重化
# （src/wire/mpegts_muxer）も持つ。OS の API も GPU も使わない
# ので、Linux の CI でビルドしてテストし、RealtimeSanitizer の検査も行う。
# nlohmann/json は pa-engine と pa-video の間のメッセージだけに使い、公開ヘッダーには出さない。
# ソースの一覧は 1 行に 1 ファイルで書く（並行する WP の追記が衝突しにくいように）。
add_library(vocroz_video STATIC
  src/audio_feed_reader.cpp
  src/audio_feed_ring.cpp
  src/audio_feed_writer.cpp
  src/composed_frame_queue.cpp
  src/composition_plan.cpp
  src/detail/base64_utils.cpp
  src/detail/h264_nal_utils.cpp
  src/frame_drop_policy.cpp
  src/production_rules.cpp
  src/program_state.cpp
  src/recording_muxer.cpp
  src/recording_paths.cpp
  src/recording_recovery.cpp
  src/sample_clock_mapper.cpp
  src/source_status.cpp
  src/state/source_state_machine.cpp
  src/stream_output.cpp
  src/video_canvas.cpp
  src/video_pipeline.cpp
  src/video_production.cpp
  src/video_recorder.cpp
  src/video_streamer.cpp
  src/wire/fmp4_reader.cpp
  src/wire/fmp4_writer.cpp
  src/wire/link_message_codec.cpp
  src/wire/mpegts_muxer.cpp
)
add_library(vocroz::video ALIAS vocroz_video)
target_include_directories(vocroz_video
  PUBLIC include
  PRIVATE src)
target_link_libraries(vocroz_video
  PUBLIC vocroz::audio_core vocroz::common
  PRIVATE nlohmann_json::nlohmann_json)
vocroz_set_warnings(vocroz_video)

if(VOCROZ_BUILD_TESTS)
  # ポートのフェイク。V4〜V8 のパイプラインと、apps のテストからも
  # #include "fakes/fake_frame_source.h" などの形で使える。
  add_library(vocroz_video_fakes INTERFACE)
  add_library(vocroz::video_fakes ALIAS vocroz_video_fakes)
  target_include_directories(vocroz_video_fakes INTERFACE tests)
  target_link_libraries(vocroz_video_fakes INTERFACE vocroz::video)

  vocroz_add_unit_test(video_tests
    tests/audio_feed_concurrency_test.cpp
    tests/audio_feed_ring_test.cpp
    tests/base64_utils_test.cpp
    tests/composed_frame_queue_test.cpp
    tests/composition_plan_test.cpp
    tests/fakes_test.cpp
    tests/fmp4_reader_test.cpp
    tests/fmp4_writer_test.cpp
    tests/frame_drop_policy_test.cpp
    tests/h264_nal_utils_test.cpp
    tests/link_message_codec_test.cpp
    tests/mpegts_muxer_test.cpp
    tests/production_rules_test.cpp
    tests/program_state_test.cpp
    tests/recording_muxer_test.cpp
    tests/recording_paths_test.cpp
    tests/recording_recovery_test.cpp
    tests/sample_clock_mapper_test.cpp
    tests/source_state_machine_test.cpp
    tests/video_canvas_test.cpp
    tests/video_pipeline_test.cpp
    tests/video_production_test.cpp
    tests/video_recorder_test.cpp
    tests/video_streamer_test.cpp
  )
  # 単体テストは src/ の内部の型（状態機械、編集の規則、共有メモリの配置）も直接確かめる。
  target_include_directories(video_tests PRIVATE src)
  target_link_libraries(video_tests PRIVATE
    vocroz::video
    vocroz::video_fakes
    vocroz::audio_core_fakes
    vocroz::common_fakes)
endif()

# 信頼境界のパーサーのファジング（cmake/Fuzzing.cmake）。
if(VOCROZ_BUILD_FUZZERS)
  vocroz_add_fuzzer(video_link_codec_fuzz tests/fuzz/link_codec_fuzz.cpp)
  target_link_libraries(video_link_codec_fuzz PRIVATE vocroz::video)
  vocroz_add_fuzzer(video_fmp4_reader_fuzz tests/fuzz/fmp4_reader_fuzz.cpp)
  target_link_libraries(video_fmp4_reader_fuzz PRIVATE vocroz::video)
  # 多重化は src/wire/ の内部の型なので、src/ を直接読む。
  vocroz_add_fuzzer(video_mpegts_muxer_fuzz tests/fuzz/mpegts_muxer_fuzz.cpp)
  target_include_directories(video_mpegts_muxer_fuzz PRIVATE src)
  target_link_libraries(video_mpegts_muxer_fuzz PRIVATE vocroz::video)
endif()
