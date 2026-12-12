// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-video の間のメッセージの JSON の単体テスト。形が両方のプロセスで同じに
// 読めることと、相手のプロセスからの不正な文字列を拒むことを確かめる。

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/video/constants.h"
#include "vocroz/video/link_codec.h"

namespace vocroz::video {
namespace {

VideoProgramState sample_state() {
    VideoProgramState state;
    state.canvas = VideoCanvas{1280, 720, 60};
    VideoSource window;
    window.id = "src-win";
    window.kind = VideoSourceKind::kWindow;
    window.window_executable = "obs64.exe";
    window.window_title = "配信 – OBS";
    window.capture_cursor = true;
    VideoSource still;
    still.id = "src-still";
    still.kind = VideoSourceKind::kStillImage;
    still.still_image_path = "logos/title.png";
    state.sources = {window, still};
    state.media_folder = R"(C:\Users\演者\Music\VOCROZ)";
    state.program = VideoScene{"scene-main",
                               "",
                               {VideoLayer{"layer-bg", "src-still", LayerGeometry{}},
                                VideoLayer{"layer-win", "src-win",
                                           LayerGeometry{Rect{0.25, -0.125, 0.5, 0.75},
                                                         CropInsets{0.1, 0.0, 0.05, 0.2}, 0.3}}}};
    return state;
}

// 上限まで詰めた状態（すべてのソースが長い識別子のウィンドウ、レイヤーも上限まで）。
VideoProgramState largest_state() {
    VideoProgramState state;
    for (std::size_t i = 0; i < kMaxVideoSources; ++i) {
        VideoSource source;
        source.id = "src-" + std::string(kMaxVideoIdBytes - 7, 'a') + std::to_string(100 + i);
        source.kind = VideoSourceKind::kWindow;
        source.window_executable = std::string(kMaxCaptureIdentifierBytes, 'e');
        source.window_title = std::string(kMaxCaptureIdentifierBytes, 't');
        state.sources.push_back(source);
    }
    VideoScene scene{"scene-" + std::string(kMaxVideoIdBytes - 6, 's'), "", {}};
    for (std::size_t i = 0; i < kMaxVideoLayersPerScene; ++i) {
        scene.layers.push_back(VideoLayer{
            "layer-" + std::string(kMaxVideoIdBytes - 9, 'l') + std::to_string(100 + i),
            state.sources[i].id,
            LayerGeometry{
                Rect{-0.123456789012345, 0.987654321098765, 1.23456789012345, 0.333333333333333},
                CropInsets{0.111111111111111, 0.222222222222222, 0.333333333333333,
                           0.444444444444444},
                0.555555555555555}});
    }
    state.program = scene;
    state.media_folder = std::string(kMaxVideoMediaFolderBytes, 'm');
    return state;
}

TEST(LinkMessageCodecTest, EncodesVideoToEngineMessages) {
    EXPECT_EQ(encode_video_to_engine(VideoHello{1}), R"({"protocol_version":1,"type":"hello"})");
    EXPECT_EQ(encode_video_to_engine(VideoHeartbeat{12}), R"({"seq":12,"type":"heartbeat"})");
}

TEST(LinkMessageCodecTest, EncodesEngineToVideoMessages) {
    EXPECT_EQ(encode_engine_to_video(VideoShutdown{}), R"({"type":"shutdown"})");
}

TEST(LinkMessageCodecTest, RoundTripsAllMessages) {
    for (const VideoToEngineMessage& message :
         {VideoToEngineMessage{VideoHello{kLinkProtocolVersion}},
          VideoToEngineMessage{VideoHeartbeat{0}},
          VideoToEngineMessage{VideoHeartbeat{UINT64_MAX}}}) {
        const auto decoded = decode_video_to_engine(encode_video_to_engine(message));
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded.value(), message);
    }
    const auto shutdown = decode_engine_to_video(encode_engine_to_video(VideoShutdown{}));
    ASSERT_TRUE(shutdown.has_value());
    EXPECT_TRUE(std::holds_alternative<VideoShutdown>(shutdown.value()));
}

TEST(LinkMessageCodecTest, RoundTripsStateAndPreviewMessages) {
    const std::vector<std::uint8_t> jpeg{0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0xFF, 0xD9};
    for (const VideoToEngineMessage& message :
         {VideoToEngineMessage{VideoSourceReport{"src-a", SourceStatusEvent::kAcquired}},
          VideoToEngineMessage{VideoSourceReport{"src-a", SourceStatusEvent::kLost}},
          VideoToEngineMessage{VideoSourceReport{"src-a", SourceStatusEvent::kUnsupported}},
          VideoToEngineMessage{make_preview_frame(jpeg)}}) {
        const auto decoded = decode_video_to_engine(encode_video_to_engine(message));
        ASSERT_TRUE(decoded.has_value()) << encode_video_to_engine(message);
        EXPECT_EQ(decoded.value(), message);
    }
    auto black = sample_state();
    black.program.reset();
    for (const EngineToVideoMessage& message :
         {EngineToVideoMessage{VideoStateUpdate{sample_state()}},
          EngineToVideoMessage{VideoStateUpdate{black}},
          EngineToVideoMessage{VideoStateUpdate{VideoProgramState{}}},
          EngineToVideoMessage{VideoPreviewRequest{true}},
          EngineToVideoMessage{VideoPreviewRequest{false}}}) {
        const auto decoded = decode_engine_to_video(encode_engine_to_video(message));
        ASSERT_TRUE(decoded.has_value()) << encode_engine_to_video(message);
        EXPECT_EQ(decoded.value(), message);
    }
}

TEST(LinkMessageCodecTest, EncodesPreviewAsBase64) {
    const std::vector<std::uint8_t> jpeg{'f', 'o', 'o'};
    EXPECT_EQ(encode_video_to_engine(make_preview_frame(jpeg)),
              R"({"jpeg":"Zm9v","type":"preview"})");
    EXPECT_EQ(encode_engine_to_video(VideoPreviewRequest{true}),
              R"({"enabled":true,"type":"set_preview"})");
}

TEST(LinkMessageCodecTest, LargestStateFitsInOneMessage) {
    const auto text = encode_engine_to_video(VideoStateUpdate{largest_state()});
    EXPECT_LE(text.size(), kMaxLinkMessageBytes);
    const auto decoded = decode_engine_to_video(text);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value(), EngineToVideoMessage{VideoStateUpdate{largest_state()}});
}

TEST(LinkMessageCodecTest, LargestPreviewFitsInOneMessage) {
    const std::vector<std::uint8_t> jpeg(kMaxPreviewJpegBytes, 0xAB);
    const auto text = encode_video_to_engine(make_preview_frame(jpeg));
    EXPECT_LE(text.size(), kMaxLinkMessageBytes);
    EXPECT_TRUE(decode_video_to_engine(text).has_value());
    const std::vector<std::uint8_t> too_large(kMaxPreviewJpegBytes + 1, 0xAB);
    EXPECT_EQ(decode_video_to_engine(encode_video_to_engine(make_preview_frame(too_large))).error(),
              LinkDecodeError::kInvalidField);
}

TEST(LinkMessageCodecTest, RejectsInvalidStateAndReports) {
    // pa-video は受け取った状態を検証済みとして描くので、規則に合わない値は丸ごと拒む。
    const auto reject_state = [](const VideoProgramState& state) {
        return decode_engine_to_video(encode_engine_to_video(VideoStateUpdate{state})).error();
    };
    auto state = sample_state();
    state.canvas.fps = 25;
    EXPECT_EQ(reject_state(state), LinkDecodeError::kInvalidField);
    state = sample_state();
    state.sources[1].still_image_path = "../outside.png";
    EXPECT_EQ(reject_state(state), LinkDecodeError::kInvalidField);
    state = sample_state();
    state.sources[1].id = state.sources[0].id;
    EXPECT_EQ(reject_state(state), LinkDecodeError::kInvalidField);
    state = sample_state();
    state.program->layers[0].source_id = "src-missing";
    EXPECT_EQ(reject_state(state), LinkDecodeError::kInvalidField);
    state = sample_state();
    state.program->layers[1].id = state.program->layers[0].id;
    EXPECT_EQ(reject_state(state), LinkDecodeError::kInvalidField);
    state = sample_state();
    state.program->layers[0].geometry.opacity = 1.5;
    EXPECT_EQ(reject_state(state), LinkDecodeError::kInvalidField);
    state = sample_state();
    state.program->layers[0].geometry.crop = CropInsets{0.6, 0.0, 0.5, 0.0};
    EXPECT_EQ(reject_state(state), LinkDecodeError::kInvalidField);
    state = sample_state();
    state.media_folder = std::string(kMaxVideoMediaFolderBytes + 1, 'm');
    EXPECT_EQ(reject_state(state), LinkDecodeError::kInvalidField);

    EXPECT_EQ(
        decode_video_to_engine(R"({"type":"source_status","source_id":"src-a","event":"reset"})")
            .error(),
        LinkDecodeError::kInvalidField);
    EXPECT_EQ(
        decode_video_to_engine(R"({"type":"source_status","source_id":"scene-a","event":"lost"})")
            .error(),
        LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"preview","jpeg":"Zm9v YmFy"})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"preview","jpeg":""})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_engine_to_video(R"({"type":"set_preview","enabled":1})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_engine_to_video(
                  R"({"type":"state","canvas":{"width":1920,"height":1080,"fps":30},"sources":[]})")
                  .error(),
              LinkDecodeError::kInvalidField);
}

TEST(LinkMessageCodecTest, RejectsMalformedJson) {
    EXPECT_EQ(decode_video_to_engine("").error(), LinkDecodeError::kMalformed);
    EXPECT_EQ(decode_video_to_engine("{").error(), LinkDecodeError::kMalformed);
    EXPECT_EQ(decode_video_to_engine("[1]").error(), LinkDecodeError::kMalformed);
    EXPECT_EQ(decode_engine_to_video("\"shutdown\"").error(), LinkDecodeError::kMalformed);
}

TEST(LinkMessageCodecTest, RejectsTooLargeMessage) {
    const std::string large(kMaxLinkMessageBytes + 1, ' ');
    EXPECT_EQ(decode_video_to_engine(large).error(), LinkDecodeError::kTooLarge);
    EXPECT_EQ(decode_engine_to_video(large).error(), LinkDecodeError::kTooLarge);
}

TEST(LinkMessageCodecTest, RejectsUnknownOrMissingType) {
    EXPECT_EQ(decode_video_to_engine(R"({"seq":1})").error(), LinkDecodeError::kUnknownType);
    EXPECT_EQ(decode_video_to_engine(R"({"type":1})").error(), LinkDecodeError::kUnknownType);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"shutdown"})").error(),
              LinkDecodeError::kUnknownType);
    EXPECT_EQ(decode_engine_to_video(R"({"type":"heartbeat","seq":1})").error(),
              LinkDecodeError::kUnknownType);
}

TEST(LinkMessageCodecTest, RejectsInvalidFields) {
    // 負の数、小数、文字列、範囲外、フィールドの欠け、余計なフィールド。
    EXPECT_EQ(decode_video_to_engine(R"({"type":"heartbeat","seq":-1})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"heartbeat","seq":1.5})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"heartbeat","seq":"1"})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"hello","protocol_version":4294967296})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"hello"})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"heartbeat","seq":1,"extra":0})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_engine_to_video(R"({"type":"shutdown","now":true})").error(),
              LinkDecodeError::kInvalidField);
}

}  // namespace
}  // namespace vocroz::video

namespace vocroz::video {
namespace {

constexpr const char* kRecordingPath =
    R"(C:\Users\演者\Music\VOCROZ\20261212-101500\01-Program.mp4)";

TEST(LinkMessageCodecTest, RoundTripsRecordingMessages) {
    for (const EngineToVideoMessage& message :
         {EngineToVideoMessage{VideoRecordingStart{kRecordingPath}},
          EngineToVideoMessage{VideoRecordingStop{}},
          EngineToVideoMessage{VideoRecoveryRequest{kRecordingPath}}}) {
        const auto decoded = decode_engine_to_video(encode_engine_to_video(message));
        ASSERT_TRUE(decoded);
        EXPECT_EQ(decoded.value(), message);
    }
    for (const VideoToEngineMessage& message :
         {VideoToEngineMessage{
              VideoRecordingReport{kRecordingPath, RecordingEvent::kStarted, std::nullopt}},
          VideoToEngineMessage{
              VideoRecordingReport{kRecordingPath, RecordingEvent::kStopped, std::nullopt}},
          VideoToEngineMessage{VideoRecordingReport{kRecordingPath, RecordingEvent::kFailed,
                                                    RecordingFailure::kWriteStalled}},
          VideoToEngineMessage{VideoRecoveryReport{kRecordingPath, RecoveryOutcome::kTruncated}},
          VideoToEngineMessage{
              VideoRecoveryReport{kRecordingPath, RecoveryOutcome::kUnreadable}}}) {
        const auto decoded = decode_video_to_engine(encode_video_to_engine(message));
        ASSERT_TRUE(decoded);
        EXPECT_EQ(decoded.value(), message);
    }
}

TEST(LinkMessageCodecTest, EncodesRecordingMessages) {
    EXPECT_EQ(encode_engine_to_video(VideoRecordingStop{}), R"({"type":"stop_recording"})");
    EXPECT_EQ(
        encode_video_to_engine(VideoRecordingReport{"/m/t/01-Program.mp4", RecordingEvent::kFailed,
                                                    RecordingFailure::kDiskFull}),
        R"({"event":"failed","path":"/m/t/01-Program.mp4","reason":"disk_full","type":"recording"})");
    EXPECT_EQ(encode_video_to_engine(
                  VideoRecoveryReport{"/m/t/01-Program.mp4", RecoveryOutcome::kComplete}),
              R"({"outcome":"complete","path":"/m/t/01-Program.mp4","type":"recovered"})");
}

TEST(LinkMessageCodecTest, RejectsInvalidRecordingMessages) {
    for (const char* text : {
             R"({"type":"start_recording"})",
             R"({"type":"start_recording","path":""})",
             R"({"type":"start_recording","path":"C:\\a\\notes.txt"})",
             R"({"type":"start_recording","path":"/a.mp4","extra":1})",
             R"({"type":"recover_recording","path":7})",
             R"({"type":"stop_recording","path":"/a.mp4"})",
         }) {
        EXPECT_FALSE(decode_engine_to_video(text)) << text;
    }
    for (const char* text : {
             R"({"type":"recording","path":"/a.mp4","event":"paused"})",
             R"({"type":"recording","path":"/a.mp4","event":"failed"})",
             R"({"type":"recording","path":"/a.mp4","event":"failed","reason":"gremlins"})",
             R"({"type":"recording","path":"/a.mp4","event":"started","reason":"disk_full"})",
             R"({"type":"recording","path":"/a.wav","event":"started"})",
             R"({"type":"recovered","path":"/a.mp4","outcome":"maybe"})",
             R"({"type":"recovered","path":"/a.mp4"})",
         }) {
        EXPECT_EQ(decode_video_to_engine(text).error(), LinkDecodeError::kInvalidField) << text;
    }
}

}  // namespace
}  // namespace vocroz::video
