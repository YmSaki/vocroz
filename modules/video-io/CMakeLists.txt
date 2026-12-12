# SPDX-License-Identifier: AGPL-3.0-only
#
# video-io: video のポートの Windows の実装（docs/adr/0046-video-architecture.md）。
# Windows Graphics Capture によるウィンドウと画面のキャプチャ、WIC による静止画の読み込み、
# それらが共有する Direct3D 11 のデバイス、Direct3D 11 による合成と NV12 への変換、プレビューの JPEG。
# Media Foundation による H.264 と AAC のエンコードと、録画のファイル（V7）。libsrt による外部出力の
# SRT の送信（V8）。
# どの部品も Windows の API（C++/WinRT、D3D11、WIC）を呼び、OS に依存しない判断は video に
# 置いているので、Windows でだけビルドする（win32-support と同じ）。
if(NOT WIN32)
  return()
endif()

add_library(vocroz_video_io STATIC
  src/win/d3d11_compositor.cpp
  src/win/d3d11_gpu_device.cpp
  src/win/d3d11_nv12_converter.cpp
  src/win/d3d11_quad_renderer.cpp
  src/win/factories.cpp
  src/win/mf_aac_encoder.cpp
  src/win/mf_h264_encoder.cpp
  src/win/mf_transform_utils.cpp
  src/win/srt_stream_publisher.cpp
  src/win/wgc_capture_support.cpp
  src/win/wgc_capture_target_catalog.cpp
  src/win/wgc_frame_source.cpp
  src/win/wic_preview_encoder.cpp
  src/win/wic_still_image_source.cpp
  src/win/win32_capture_targets.cpp
  src/win/win32_recording_file.cpp
  src/win/win32_recording_storage.cpp)
add_library(vocroz::video_io ALIAS vocroz_video_io)
target_include_directories(vocroz_video_io
  PUBLIC include
  PRIVATE src)
target_link_libraries(vocroz_video_io PUBLIC vocroz::video vocroz::common)
target_compile_definitions(vocroz_video_io PRIVATE NOMINMAX UNICODE _UNICODE)
# C++/WinRT（Windows SDK のヘッダーだけのライブラリ）のヘッダーは大きなオブジェクトを作る。
target_compile_options(vocroz_video_io PRIVATE /bigobj)
# d3d11、dxgi: デバイスとテクスチャ、dwmapi: クロークの判定と窓の枠、
# windowscodecs: WIC、windowsapp: C++/WinRT（RoGetActivationFactory など）、
# d3dcompiler: 合成のシェーダーの起動時のコンパイル（Windows 10 に付属する d3dcompiler_47.dll）、
# ole32: プレビューの JPEG を書くメモリのストリーム（CreateStreamOnHGlobal）、oleaut32: VariantInit、
# mfplat、mfuuid: Media Foundation（エンコーダーの列挙と、サンプルとメディアの形式）
target_link_libraries(vocroz_video_io PRIVATE
  d3d11 dxgi dwmapi windowscodecs windowsapp d3dcompiler ole32 oleaut32 mfplat mfuuid)
# srt::srt: 外部出力の SRT の送信（cmake/libsrt.cmake。暗号は Mbed TLS）
target_link_libraries(vocroz_video_io PRIVATE srt::srt)
vocroz_set_warnings(vocroz_video_io)

if(VOCROZ_BUILD_TESTS)
  # Direct3D 11 は WARP（ソフトウェア描画）で動かすので、GPU のない CI でも動く。
  # ウィンドウと画面のキャプチャは Windows Graphics Capture を使えない環境ではスキップする。
  # エンコーダーは GPU のない CI ではソフトウェアのエンコーダーで動き、Media Foundation のない
  # 環境ではスキップする。
  vocroz_add_unit_test(video_io_tests
    tests/d3d11_compositor_test.cpp
    tests/d3d11_nv12_converter_test.cpp
    tests/mf_aac_encoder_test.cpp
    tests/mf_h264_encoder_test.cpp
    tests/srt_stream_publisher_test.cpp
    tests/wgc_capture_target_catalog_test.cpp
    tests/wgc_frame_source_test.cpp
    tests/wic_preview_encoder_test.cpp
    tests/wic_still_image_source_test.cpp
    tests/win32_recording_storage_test.cpp)
  target_compile_definitions(video_io_tests PRIVATE NOMINMAX UNICODE _UNICODE)
  target_compile_options(video_io_tests PRIVATE /bigobj)
  # テストは取り込んだテクスチャの画素を読むので、src/ の内部の型（D3d11FrameHandle、GpuDevice）を
  # 直接使う。
  target_include_directories(video_io_tests PRIVATE src tests)
  # SRT の送信のテストは、受信側の代わりの listener を libsrt で立てる。
  target_link_libraries(video_io_tests PRIVATE
    vocroz::video_io
    vocroz::common_fakes
    srt::srt
    d3d11 windowscodecs windowsapp)
endif()
