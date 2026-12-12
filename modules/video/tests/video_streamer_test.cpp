// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の外部出力（VideoStreamer）の単体テスト。接続はフェイクで、送ったバイト列をテスト用の
// MPEG-TS の読み取りで読み戻す。後半は録画（VideoRecorder）とエンコーダーを共有して送る場面を、
// 録画のテストと同じ組み立て（support/recording_rig.h）で仮想の時刻で動かす。

#include "vocroz/video/video_streamer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "fakes/fake_stream_publisher_factory.h"
#include "support/h264_samples.h"
#include "support/mpegts_reader.h"
#include "support/recording_rig.h"
#include "wire/mpegts_muxer.h"

namespace vocroz::video {
namespace {

constexpr VideoCanvas kCanvas{1280, 720, 30};
constexpr std::array<std::uint16_t, 2> kPsiPids{wire::kTsPatPid, wire::kTsPmtPid};

StreamTarget target() {
    return StreamTarget{"receiver.example", 9000, 120, StreamKeyLength::kAes128, "", "0123456789"};
}

EncodedAudioFrame audio_frame(std::int64_t timestamp) {
    return EncodedAudioFrame{std::vector<std::uint8_t>(100, 0x21), timestamp, 1024};
}

std::vector<test::ReadPes> pes_of(const test::ReadTs& ts, std::uint16_t pid) {
    std::vector<test::ReadPes> out;
    std::copy_if(ts.pes.begin(), ts.pes.end(), std::back_inserter(out),
                 [pid](const test::ReadPes& p) { return p.pid == pid; });
    return out;
}

class VideoStreamerTest : public ::testing::Test {
protected:
    void drain() {
        while (streamer_.send_step()) {
        }
    }

    void connect() {
        streamer_.start(target(), kCanvas);
        drain();
        ASSERT_EQ(streamer_.take_reports(),
                  (std::vector<VideoStreamReport>{{StreamEvent::kStarted, std::nullopt}}));
    }

    test::ReadTs sent() {
        return test::read_ts(publishers_.shared.sent, kPsiPids);
    }

    FakeStreamPublisherFactory publishers_;
    VideoStreamer streamer_{VideoStreamer::Ports{publishers_}};
};

TEST_F(VideoStreamerTest, ConnectsThenAsksEncoderForIdr) {
    EXPECT_FALSE(streamer_.media_request());
    streamer_.start(target(), kCanvas);
    EXPECT_TRUE(streamer_.active());
    // 接続するまではエンコーダーを動かさない。
    EXPECT_FALSE(streamer_.media_request());
    drain();
    EXPECT_EQ(publishers_.last_target, target());
    EXPECT_EQ(streamer_.media_request(), kCanvas);
    EXPECT_TRUE(streamer_.take_idr_request());
    EXPECT_FALSE(streamer_.take_idr_request());
    EXPECT_EQ(streamer_.take_reports(),
              (std::vector<VideoStreamReport>{{StreamEvent::kStarted, std::nullopt}}));
}

TEST_F(VideoStreamerTest, SendsFromFirstIdrWithTimestampsIn90kHz) {
    connect();
    const std::int64_t base = 480'000;
    streamer_.push_video(test::video_frame(base - 1600, false));  // IDR の前は捨てる
    streamer_.push_audio(audio_frame(base - 1024));  // IDR より前の音声も捨てる
    streamer_.push_video(test::video_frame(base, true));
    streamer_.push_audio(audio_frame(base + 960));
    streamer_.push_video(test::video_frame(base + 1600, false));
    drain();

    const auto ts = sent();
    EXPECT_TRUE(ts.errors.empty());
    EXPECT_EQ(ts.psi_packets.at(wire::kTsPatPid), 1U);
    const auto video = pes_of(ts, wire::kTsVideoPid);
    ASSERT_EQ(video.size(), 2U);
    EXPECT_EQ(video[0].pts, VideoStreamer::kInitialPts);
    EXPECT_TRUE(video[0].random_access);
    EXPECT_EQ(video[1].pts, VideoStreamer::kInitialPts + 1600 * 15 / 8);
    const auto audio = pes_of(ts, wire::kTsAudioPid);
    ASSERT_EQ(audio.size(), 1U);
    EXPECT_EQ(audio[0].pts, VideoStreamer::kInitialPts + 960 * 15 / 8);
    EXPECT_EQ(streamer_.stats().dropped_video, 1U);
    EXPECT_EQ(streamer_.stats().dropped_audio, 1U);
    EXPECT_EQ(streamer_.stats().sent_bytes, publishers_.shared.sent.size());
}

TEST_F(VideoStreamerTest, ReportsConnectFailureAndStaysStopped) {
    publishers_.connect_error = StreamFailure::kRejected;
    streamer_.start(target(), kCanvas);
    drain();
    EXPECT_EQ(streamer_.take_reports(),
              (std::vector<VideoStreamReport>{{StreamEvent::kFailed, StreamFailure::kRejected}}));
    EXPECT_FALSE(streamer_.active());
    EXPECT_FALSE(streamer_.media_request());
    // 接続していない間に届いたフレームは捨てる。
    streamer_.push_video(test::video_frame(0, true));
    drain();
    EXPECT_TRUE(publishers_.shared.sent.empty());
}

TEST_F(VideoStreamerTest, StopDisconnectsAndReportsStopped) {
    connect();
    streamer_.stop();
    EXPECT_FALSE(streamer_.media_request());
    drain();
    EXPECT_EQ(publishers_.shared.alive, 0);
    EXPECT_EQ(streamer_.take_reports(),
              (std::vector<VideoStreamReport>{{StreamEvent::kStopped, std::nullopt}}));
    // 止めた後のフレームは送らない。
    streamer_.push_video(test::video_frame(0, true));
    drain();
    EXPECT_TRUE(publishers_.shared.sent.empty());
}

TEST_F(VideoStreamerTest, StopBeforeConnectingCancelsWithoutConnecting) {
    streamer_.start(target(), kCanvas);
    streamer_.stop();
    drain();
    EXPECT_EQ(publishers_.connects, 0);
    EXPECT_EQ(streamer_.take_reports(),
              (std::vector<VideoStreamReport>{{StreamEvent::kStopped, std::nullopt}}));
}

TEST_F(VideoStreamerTest, FullSendBufferDropsUntilNextIdrAndAsksForIt) {
    connect();
    streamer_.push_video(test::video_frame(0, true, 1));
    drain();
    static_cast<void>(streamer_.take_idr_request());
    publishers_.shared.sent.clear();

    publishers_.shared.next_error = VideoIoError::kBufferFull;
    streamer_.push_video(test::video_frame(1600, false, 2));  // 送れない
    streamer_.push_video(test::video_frame(3200, false, 3));  // 次の IDR まで捨てる
    streamer_.push_audio(audio_frame(3200));  // 捨てている間の音声も捨てる
    drain();
    EXPECT_TRUE(publishers_.shared.sent.empty());
    EXPECT_TRUE(streamer_.take_idr_request());
    streamer_.push_video(test::video_frame(4800, true, 4));
    drain();
    const auto video = pes_of(sent(), wire::kTsVideoPid);
    ASSERT_EQ(video.size(), 1U);
    EXPECT_TRUE(video[0].random_access);
    EXPECT_EQ(streamer_.stats().dropped_video, 2U);
    EXPECT_EQ(streamer_.stats().dropped_audio, 1U);
    EXPECT_TRUE(streamer_.active());
}

TEST_F(VideoStreamerTest, LongQueueIsDroppedAndRestartsAtIdr) {
    connect();
    // 送信スレッドが動かない間に、上限を超える長さのフレームが溜まる。
    std::int64_t t = 0;
    streamer_.push_video(test::video_frame(t, true));
    while (t <= VideoStreamer::kMaxQueuedSeconds * kVideoTimescale) {
        t += 1600;
        streamer_.push_video(test::video_frame(t, false));
    }
    EXPECT_TRUE(streamer_.take_idr_request());
    streamer_.push_video(test::video_frame(t + 1600, false));  // IDR の前は送れない
    streamer_.push_video(test::video_frame(t + 3200, true));
    drain();
    const auto video = pes_of(sent(), wire::kTsVideoPid);
    ASSERT_EQ(video.size(), 1U);
    EXPECT_TRUE(video[0].random_access);
}

TEST_F(VideoStreamerTest, ConnectionLossStopsAndReports) {
    connect();
    publishers_.shared.next_error = VideoIoError::kConnectionFailed;
    streamer_.push_video(test::video_frame(0, true));
    drain();
    EXPECT_EQ(
        streamer_.take_reports(),
        (std::vector<VideoStreamReport>{{StreamEvent::kFailed, StreamFailure::kConnectionLost}}));
    EXPECT_FALSE(streamer_.active());
    EXPECT_FALSE(streamer_.media_request());
    EXPECT_EQ(publishers_.shared.alive, 0);
}

TEST_F(VideoStreamerTest, EncoderFailureStopsAndReports) {
    connect();
    streamer_.fail_media(StreamFailure::kEncoderUnavailable);
    EXPECT_FALSE(streamer_.media_request());
    drain();
    EXPECT_EQ(streamer_.take_reports(),
              (std::vector<VideoStreamReport>{
                  {StreamEvent::kFailed, StreamFailure::kEncoderUnavailable}}));
    EXPECT_FALSE(streamer_.active());
    EXPECT_EQ(publishers_.shared.alive, 0);
}

TEST_F(VideoStreamerTest, ConnectionTestConnectsAndDisconnects) {
    streamer_.test(target());
    drain();
    EXPECT_EQ(publishers_.connects, 1);
    EXPECT_EQ(publishers_.shared.alive, 0);
    EXPECT_FALSE(streamer_.active());
    EXPECT_EQ(streamer_.take_reports(),
              (std::vector<VideoStreamReport>{{StreamEvent::kTestSucceeded, std::nullopt}}));

    publishers_.connect_error = StreamFailure::kResolveFailed;
    streamer_.test(target());
    drain();
    EXPECT_EQ(streamer_.take_reports(),
              (std::vector<VideoStreamReport>{
                  {StreamEvent::kTestFailed, StreamFailure::kResolveFailed}}));
}

// --- 録画とエンコーダーを共有する ---

constexpr const char* kPath = "/media/20261212-101500/01-Program.mp4";

class VideoStreamerSharingTest : public ::testing::Test {
protected:
    void start_stream() {
        rig_.streamer_.start(target(), VideoCanvas{1920, 1080, 30});
        while (rig_.streamer_.send_step()) {
        }
        ASSERT_EQ(rig_.streamer_.take_reports(),
                  (std::vector<VideoStreamReport>{{StreamEvent::kStarted, std::nullopt}}));
    }

    test::ReadTs sent() {
        return test::read_ts(rig_.publishers_.shared.sent, kPsiPids);
    }

    testing::RecordingRig rig_;
};

TEST_F(VideoStreamerSharingTest, StreamsWithoutRecordingAndReleasesEncoderOnStop) {
    start_stream();
    rig_.run(2.0);
    EXPECT_EQ(rig_.encoders_.video_created, 1);
    const auto ts = sent();
    EXPECT_TRUE(ts.errors.empty());
    const auto video = pes_of(ts, wire::kTsVideoPid);
    // 2 秒の 30 fps。最初の IDR から送る。
    ASSERT_GE(video.size(), 55U);
    EXPECT_TRUE(video.front().random_access);
    EXPECT_EQ(video.front().pts, VideoStreamer::kInitialPts);
    // 1 秒ごとに IDR（受信側が途中から受けても復号を始められる）。
    const auto idrs = std::count_if(video.begin(), video.end(),
                                    [](const test::ReadPes& p) { return p.random_access; });
    EXPECT_GE(idrs, 2);
    EXPECT_FALSE(pes_of(ts, wire::kTsAudioPid).empty());
    EXPECT_TRUE(rig_.queue_.is_open());
    EXPECT_TRUE(rig_.storage_.files.empty());

    rig_.streamer_.stop();
    rig_.run(0.1);
    EXPECT_FALSE(rig_.queue_.is_open());
    EXPECT_EQ(rig_.publishers_.shared.alive, 0);
}

TEST_F(VideoStreamerSharingTest, RecordingJoinsRunningEncoderAtNextIdr) {
    start_stream();
    rig_.run(1.5);
    const auto created = rig_.encoders_.video_created;
    rig_.recorder().start(kPath, VideoCanvas{1920, 1080, 30});
    rig_.run(2.0);
    rig_.recorder().stop();
    rig_.run(0.2);
    // エンコーダーは 1 組だけ。
    EXPECT_EQ(rig_.encoders_.video_created, created);
    const auto reports = rig_.recorder().take_reports();
    ASSERT_EQ(reports.size(), 2U);
    EXPECT_EQ(std::get<VideoRecordingReport>(reports[1]).event, RecordingEvent::kStopped);
    // 録画のファイルは、録画を始めた後の最初の IDR から書かれている（頭がある）。
    EXPECT_FALSE(rig_.storage_.files.at(kPath)->bytes.empty());
    // 録画を止めても外部出力は続く。
    EXPECT_TRUE(rig_.queue_.is_open());
    EXPECT_TRUE(rig_.streamer_.media_request().has_value());
}

TEST_F(VideoStreamerSharingTest, StreamStartsWhileRecordingWithSameEncoder) {
    rig_.recorder().start(kPath, VideoCanvas{1920, 1080, 30});
    rig_.run(1.0);
    start_stream();
    rig_.run(1.5);
    EXPECT_EQ(rig_.encoders_.video_created, 1);
    const auto video = pes_of(sent(), wire::kTsVideoPid);
    ASSERT_FALSE(video.empty());
    // 接続した直後に IDR を求めるので、次の 1 秒の IDR を待たずに送り始める。
    EXPECT_TRUE(video.front().random_access);
    rig_.streamer_.stop();
    rig_.run(0.2);
    // 外部出力を止めても録画は続く。
    EXPECT_TRUE(rig_.queue_.is_open());
}

TEST_F(VideoStreamerSharingTest, EncoderUnavailableFailsStream) {
    rig_.encoders_.video_error = VideoIoError::kUnsupported;
    start_stream();
    rig_.run(0.1);
    EXPECT_EQ(rig_.streamer_.take_reports(),
              (std::vector<VideoStreamReport>{
                  {StreamEvent::kFailed, StreamFailure::kEncoderUnavailable}}));
    EXPECT_FALSE(rig_.queue_.is_open());
}

TEST_F(VideoStreamerSharingTest, EncoderFailureStopsBothRecordingAndStream) {
    rig_.recorder().start(kPath, VideoCanvas{1920, 1080, 30});
    start_stream();
    rig_.run(1.0);
    rig_.encoders_.video->fail_with = VideoIoError::kDeviceLost;
    rig_.run(0.2);
    EXPECT_EQ(rig_.streamer_.take_reports(),
              (std::vector<VideoStreamReport>{{StreamEvent::kFailed, StreamFailure::kDeviceLost}}));
    const auto reports = rig_.recorder().take_reports();
    ASSERT_FALSE(reports.empty());
    const auto& last = std::get<VideoRecordingReport>(reports.back());
    EXPECT_EQ(last.event, RecordingEvent::kFailed);
    EXPECT_EQ(last.failure, RecordingFailure::kDeviceLost);
    EXPECT_FALSE(rig_.queue_.is_open());
}

}  // namespace
}  // namespace vocroz::video
