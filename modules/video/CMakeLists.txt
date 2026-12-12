# SPDX-License-Identifier: AGPL-3.0-only
#
# video: 映像のドメイン（docs/adr/0046-video-architecture.md）。ソース、レイヤー、シーンの値型と
# 編集の規則、合成の幾何計算、ソースの喪失、サンプルクロックへの写像、フレームを捨てる規則と、
# キャプチャ、合成、エンコード、録画ファイル、外部出力のポートを持つ。OS の API も GPU も使わない
# ので、Linux の CI でビルドしてテストする。
add_library(vocroz_video STATIC
  src/composition_plan.cpp
  src/frame_drop_policy.cpp
  src/production_rules.cpp
  src/sample_clock_mapper.cpp
  src/source_status.cpp
  src/state/source_state_machine.cpp
  src/video_canvas.cpp
  src/video_production.cpp)
add_library(vocroz::video ALIAS vocroz_video)
target_include_directories(vocroz_video
  PUBLIC include
  PRIVATE src)
target_link_libraries(vocroz_video
  PUBLIC vocroz::common)
vocroz_set_warnings(vocroz_video)

if(VOCROZ_BUILD_TESTS)
  # ポートのフェイク。V4〜V8 のパイプラインと、apps のテストからも
  # #include "fakes/fake_frame_source.h" などの形で使える。
  add_library(vocroz_video_fakes INTERFACE)
  add_library(vocroz::video_fakes ALIAS vocroz_video_fakes)
  target_include_directories(vocroz_video_fakes INTERFACE tests)
  target_link_libraries(vocroz_video_fakes INTERFACE vocroz::video)

  vocroz_add_unit_test(video_tests
    tests/composition_plan_test.cpp
    tests/fakes_test.cpp
    tests/frame_drop_policy_test.cpp
    tests/production_rules_test.cpp
    tests/sample_clock_mapper_test.cpp
    tests/source_state_machine_test.cpp
    tests/video_canvas_test.cpp
    tests/video_production_test.cpp)
  # 単体テストは src/ の内部の型（状態機械、編集の規則）も直接確かめる。
  target_include_directories(video_tests PRIVATE src)
  target_link_libraries(video_tests PRIVATE
    vocroz::video
    vocroz::video_fakes)
endif()
