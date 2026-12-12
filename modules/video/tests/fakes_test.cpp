// SPDX-License-Identifier: AGPL-3.0-only
//
// video のポートのフェイクの単体テスト。V4〜V8 のパイプラインのテストがこれらに依存するので、
// フェイク自体が決定的に動くことと、ポートの約束（最新の 1 枚だけを持つ、喪失を知らせる、
// バッファがいっぱいなら待たずに失敗を返す）を守ることを確かめる。

#include <array>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "fakes/fake_audio_encoder.h"
#include "fakes/fake_capture_target_catalog.h"
#include "fakes/fake_compositor.h"
#include "fakes/fake_frame_handle.h"
#include "fakes/fake_frame_source.h"
#include "fakes/fake_frame_source_listener.h"
#include "fakes/fake_preview_encoder.h"
#include "fakes/fake_recording_file.h"
#include "fakes/fake_recording_storage.h"
#include "fakes/fake_stream_publisher.h"
#include "fakes/fake_video_encoder.h"

namespace vocroz::video {
namespace {

TEST(FakeFrameSourceTest, KeepsOnlyTheLatestFrameAndReportsLoss) {
    FakeFrameSourceListener listener;
    FakeFrameSource source{"src-a", listener};
    FrameSource& port = source;
    EXPECT_EQ(port.latest_frame(), std::nullopt);

    source.push(make_fake_frame(1, {1280, 720}));
    source.push(make_fake_frame(2, {1280, 720}));
    const auto latest = port.latest_frame();
    ASSERT_TRUE(latest);
    EXPECT_EQ(fake_frame_serial(*latest), 2U);
    EXPECT_EQ(source.replaced(), 1);

    source.lose();
    EXPECT_EQ(port.latest_frame(), std::nullopt);
    EXPECT_EQ(listener.lost, std::vector<std::string>{"src-a"});
}

TEST(FakeCaptureTargetCatalogTest, ReturnsTargetsOrFailure) {
    FakeCaptureTargetCatalog catalog;
    CaptureTarget target;
    target.identity.kind = VideoSourceKind::kDisplay;
    target.identity.display_device = R"(\\.\DISPLAY1)";
    target.size = {1920, 1080};
    catalog.targets.push_back(target);
    CaptureTargetCatalog& port = catalog;
    ASSERT_TRUE(port.list_targets());
    EXPECT_EQ(port.list_targets().value(), catalog.targets);
    catalog.failure = VideoIoError::kUnsupported;
    EXPECT_EQ(port.list_targets().error(), VideoIoError::kUnsupported);
}

TEST(FakeCompositorTest, ReturnsCanvasSizedFramesInOrder) {
    FakeCompositor compositor;
    Compositor& port = compositor;
    const std::array<ComposeItem, 1> items{
        ComposeItem{make_fake_frame(7, {640, 360}), {0, 0, 640, 360}, {0, 0, 1920, 1080}, 1.0}};
    const auto first = port.compose(VideoCanvas{}, items);
    ASSERT_TRUE(first);
    EXPECT_EQ(fake_frame_serial(first.value()), 1U);
    EXPECT_EQ(first.value().size, (Size{1920, 1080}));
    ASSERT_EQ(compositor.last_items.size(), 1U);
    EXPECT_EQ(fake_frame_serial(compositor.last_items[0].frame), 7U);
    compositor.failure = VideoIoError::kDeviceLost;
    EXPECT_EQ(port.compose(VideoCanvas{}, {}).error(), VideoIoError::kDeviceLost);
}

TEST(FakeEncodersTest, VideoEncoderMarksFirstAndRequestedFramesAsIdr) {
    FakeVideoEncoder encoder;
    VideoEncoder& port = encoder;
    const auto frame = make_fake_frame(1, {1920, 1080});
    EXPECT_TRUE(port.encode(frame, 0).value()[0].idr);
    EXPECT_FALSE(port.encode(frame, 1600).value()[0].idr);
    port.request_idr();
    EXPECT_TRUE(port.encode(frame, 3200).value()[0].idr);
    EXPECT_EQ(encoder.timestamps, (std::vector<std::int64_t>{0, 1600, 3200}));

    FakeAudioEncoder audio;
    AudioEncoder& audio_port = audio;
    const std::array<float, 4> samples{0.5F, -0.5F, 0.25F, -0.25F};
    audio.priming = 64;
    EXPECT_EQ(audio_port.priming_samples(), 64U);
    // 最初は先頭の遅れの無音を前に出し、出力の時間軸を遅らせる。
    const auto first = audio_port.encode(samples, 480).value();
    ASSERT_EQ(first.size(), 2U);
    EXPECT_EQ(first[0].timestamp, 416);
    EXPECT_EQ(first[0].duration, 64U);
    EXPECT_EQ(first[1].timestamp, 480);
    EXPECT_EQ(first[1].duration, 2U);
    EXPECT_EQ(first[1].data.size(), sizeof(samples));
    EXPECT_EQ(audio_port.encode(samples, 482).value().size(), 1U);
}

TEST(FakePreviewEncoderTest, FailsWhenJpegExceedsLimit) {
    FakePreviewEncoder encoder;
    PreviewEncoder& port = encoder;
    const auto frame = make_fake_frame(1, {1920, 1080});
    EXPECT_EQ(port.encode(frame, {480, 270}, 4096).value().size(), 1024U);
    EXPECT_EQ(encoder.last_size, (Size{480, 270}));
    EXPECT_EQ(port.encode(frame, {480, 270}, 512).error(), VideoIoError::kEncodeFailed);
}

TEST(FakeRecordingFileTest, WritesTruncatesAndFailsWhenFull) {
    FakeRecordingFile file;
    RecordingFile& port = file;
    const std::array<std::uint8_t, 4> bytes{1, 2, 3, 4};
    ASSERT_TRUE(port.write(bytes));
    ASSERT_TRUE(port.truncate(2));
    EXPECT_EQ(file.bytes(), (std::vector<std::uint8_t>{1, 2}));
    EXPECT_EQ(port.size().value(), 2U);
    std::array<std::uint8_t, 1> one{};
    ASSERT_TRUE(port.read(1, one));
    EXPECT_EQ(one[0], 2);
    EXPECT_FALSE(port.read(2, one));
    file.capacity = 4;
    EXPECT_EQ(port.write(bytes).error(), VideoIoError::kDiskFull);
    file.fail_writes = true;
    EXPECT_EQ(port.write(one).error(), VideoIoError::kWriteFailed);
    ASSERT_TRUE(port.close());
    EXPECT_TRUE(file.closed());
}

TEST(FakeRecordingStorageTest, CreatesWithMarkerAndReopens) {
    FakeRecordingStorage storage;
    RecordingStorage& port = storage;
    auto file = port.create("/m/take/01-Program.mp4");
    ASSERT_TRUE(file);
    EXPECT_TRUE(storage.markers.contains("/m/take/01-Program.mp4"));
    EXPECT_EQ(port.create("/m/take/01-Program.mp4").error(), VideoIoError::kWriteFailed);
    const std::array<std::uint8_t, 2> bytes{7, 8};
    ASSERT_TRUE(file.value()->write(bytes));
    ASSERT_TRUE(file.value()->close());
    auto reopened = port.open("/m/take/01-Program.mp4");
    ASSERT_TRUE(reopened);
    EXPECT_EQ(reopened.value()->size().value(), 2U);
    ASSERT_TRUE(port.clear_marker("/m/take/01-Program.mp4"));
    EXPECT_TRUE(storage.markers.empty());
    EXPECT_FALSE(port.open("/m/other.mp4"));
}

TEST(FakeStreamPublisherTest, ReturnsBufferFullWithoutSending) {
    FakeStreamPublisher publisher;
    StreamPublisher& port = publisher;
    const std::array<std::uint8_t, 188> packet{};
    ASSERT_TRUE(port.send(packet));
    publisher.buffer_full = true;
    EXPECT_EQ(port.send(packet).error(), VideoIoError::kBufferFull);
    EXPECT_EQ(publisher.sent_bytes, 188U);
}

}  // namespace
}  // namespace vocroz::video
