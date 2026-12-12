// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画（VideoRecorder）の単体テスト。共有メモリのリング、フレームの待ち行列、エンコーダーと
// ファイルのフェイクで組み立て（support/recording_rig.h）、仮想の時刻で動かす。

#include "vocroz/video/video_recorder.h"

#include <cstring>

#include <gtest/gtest.h>

#include "vocroz/video/fmp4_reader.h"
#include "vocroz/video/recording_paths.h"

#include "support/recording_rig.h"

namespace vocroz::video {
namespace {

using testing::RecordingRig;

constexpr const char* kPath = "/media/20261212-101500/01-Program.mp4";

class VideoRecorderTest : public ::testing::Test {
protected:
    const std::vector<std::uint8_t>& file() {
        return rig_.storage_.files.at(kPath)->bytes;
    }

    Fmp4Timeline timeline() {
        const auto& bytes = file();
        auto read = read_fmp4_timeline(bytes.size(), make_memory_read_at(bytes));
        EXPECT_TRUE(read);
        return read ? read.value() : Fmp4Timeline{};
    }

    std::vector<RecorderReport> reports() {
        return rig_.recorder().take_reports();
    }

    RecordingRig rig_;
};

VideoRecordingReport recording(RecordingEvent event,
                               std::optional<RecordingFailure> failure = std::nullopt) {
    return VideoRecordingReport{kPath, event, failure};
}

TEST(RecordingVideoBitrateTest, FollowsCanvas) {
    EXPECT_EQ(recording_video_bitrate({1920, 1080, 30}), 8'000'000U);
    EXPECT_EQ(recording_video_bitrate({1920, 1080, 60}), 12'000'000U);
    EXPECT_EQ(recording_video_bitrate({1280, 720, 30}), 4'000'000U);
    EXPECT_EQ(recording_video_bitrate({1280, 720, 60}), 6'000'000U);
}

TEST_F(VideoRecorderTest, RecordsOneSecondFragmentsAndClosesWithIndex) {
    rig_.run(0.5);
    rig_.recorder().start(kPath, VideoCanvas{1920, 1080, 30});
    rig_.run(2.5);
    EXPECT_TRUE(rig_.storage_.markers.contains(kPath));
    rig_.recorder().stop();
    rig_.run(0.1);
    EXPECT_EQ(reports(), (std::vector<RecorderReport>{recording(RecordingEvent::kStarted),
                                                      recording(RecordingEvent::kStopped)}));
    EXPECT_FALSE(rig_.storage_.markers.contains(kPath));
    EXPECT_TRUE(rig_.storage_.files.at(kPath)->closed);
    EXPECT_EQ(rig_.encoders_.last_video_bitrate, 8'000'000U);
    EXPECT_EQ(rig_.encoders_.last_audio_bitrate, kRecordingAudioBitrate);
    const auto layout = scan_fmp4(file().size(), make_memory_read_at(file()));
    ASSERT_TRUE(layout);
    EXPECT_TRUE(layout.value().finished);
    // IDR を 1 秒ごとに求めるので、2.5 秒の録画は 3 つのフラグメントになる。
    EXPECT_EQ(layout.value().fragments, 3U);
    const auto t = timeline();
    const auto* video = t.find(kFmp4VideoHandler);
    ASSERT_NE(video, nullptr);
    ASSERT_GE(video->samples.size(), 70U);
    EXPECT_EQ(video->samples.front().decode_time, 0U);
    for (std::size_t i = 1; i < video->samples.size(); ++i) {
        // 30 fps の間隔（1600）から、写像の丸めの 1 刻み以内。
        const auto step = video->samples[i].decode_time - video->samples[i - 1].decode_time;
        EXPECT_NEAR(static_cast<double>(step), 1600.0, 1.0) << i;
    }
}

TEST_F(VideoRecorderTest, AudioStartsAtFirstFrameAndKeepsSamplePositions) {
    rig_.encoders_.priming = 1024;
    // 音声の値をサンプル位置から決め、ファイルから読み戻して位置を確かめる。
    rig_.signal = [](std::uint64_t position) { return static_cast<float>(position % 4096); };
    rig_.run(0.5);
    rig_.recorder().start(kPath, VideoCanvas{1280, 720, 30});
    rig_.run(1.5);
    rig_.recorder().stop();
    rig_.run(0.1);
    const auto t = timeline();
    const auto* audio = t.find(kFmp4SoundHandler);
    ASSERT_NE(audio, nullptr);
    EXPECT_EQ(audio->media_start, 1024);
    ASSERT_GE(audio->samples.size(), 2U);
    // 先頭の遅れの後の、表示の時刻 0 のサンプルは、録画の始まり（最初のフレームの位置）の音声。
    const auto start = static_cast<std::uint64_t>(rig_.encoders_.video_timestamps.front());
    const auto& first = audio->samples[1];
    EXPECT_EQ(first.decode_time, 1024U);
    float left = -1.0F;
    std::memcpy(&left, file().data() + first.offset, sizeof(float));
    EXPECT_EQ(left, static_cast<float>(start % 4096));
    // 音声は欠けずに続く。
    std::uint64_t expected = 0;
    for (const auto& sample : audio->samples) {
        EXPECT_EQ(sample.decode_time, expected);
        expected += sample.duration;
    }
}

TEST_F(VideoRecorderTest, FillsDroppedAudioWithSilence) {
    rig_.run(0.5);
    rig_.recorder().start(kPath, VideoCanvas{1920, 1080, 30});
    rig_.run(0.5);
    rig_.feed_audio = false;
    rig_.run(0.2);
    rig_.feed_audio = true;
    rig_.run(0.5);
    rig_.recorder().stop();
    rig_.run(0.1);
    EXPECT_GT(rig_.recorder().stats().silence_frames, 9000U);
    const auto t = timeline();
    const auto* audio = t.find(kFmp4SoundHandler);
    ASSERT_NE(audio, nullptr);
    std::uint64_t expected = 0;
    for (const auto& sample : audio->samples) {
        EXPECT_EQ(sample.decode_time, expected);
        expected += sample.duration;
    }
}

TEST_F(VideoRecorderTest, ReportsEncoderUnavailableWithoutCreatingFile) {
    rig_.encoders_.video_error = VideoIoError::kUnsupported;
    rig_.recorder().start(kPath, VideoCanvas{});
    rig_.run(0.1);
    EXPECT_EQ(reports(), (std::vector<RecorderReport>{recording(
                             RecordingEvent::kFailed, RecordingFailure::kEncoderUnavailable)}));
    EXPECT_TRUE(rig_.storage_.files.empty());
    EXPECT_FALSE(rig_.queue_.is_open());
}

TEST_F(VideoRecorderTest, StopsAndKeepsPlayablePartWhenDiskIsFull) {
    // フェイクの音声は圧縮しない（1 秒で約 384 KB）ので、2 つ目のフラグメントの途中で尽きる量。
    rig_.storage_.capacity = 1'000'000;
    rig_.run(0.5);
    rig_.recorder().start(kPath, VideoCanvas{});
    rig_.run(4.0);
    EXPECT_EQ(reports(), (std::vector<RecorderReport>{
                             recording(RecordingEvent::kStarted),
                             recording(RecordingEvent::kFailed, RecordingFailure::kDiskFull)}));
    EXPECT_FALSE(rig_.queue_.is_open());
    EXPECT_FALSE(rig_.storage_.markers.contains(kPath));
    const auto layout = scan_fmp4(file().size(), make_memory_read_at(file()));
    ASSERT_TRUE(layout);
    EXPECT_EQ(layout.value().complete_bytes, file().size());
    EXPECT_GE(layout.value().fragments, 1U);
}

TEST_F(VideoRecorderTest, StopsWhenWriterFallsBehindWithoutWaiting) {
    rig_.run(0.5);
    rig_.recorder().start(kPath, VideoCanvas{});
    // 書き出しスレッドが止まっている（ディスクが追い付かない）。エンコードは待たずに進む。
    rig_.run(6.0, false);
    EXPECT_FALSE(rig_.queue_.is_open());
    rig_.run(0.1);
    EXPECT_EQ(reports(), (std::vector<RecorderReport>{
                             recording(RecordingEvent::kStarted),
                             recording(RecordingEvent::kFailed, RecordingFailure::kWriteStalled)}));
    const auto layout = scan_fmp4(file().size(), make_memory_read_at(file()));
    ASSERT_TRUE(layout);
    EXPECT_EQ(layout.value().complete_bytes, file().size());
}

TEST_F(VideoRecorderTest, FailsWhenNoClockMappingArrives) {
    rig_.publish_anchor = false;
    rig_.recorder().start(kPath, VideoCanvas{});
    rig_.run(VideoRecorder::kStartTimeoutSeconds + 1.0);
    EXPECT_EQ(reports(), (std::vector<RecorderReport>{
                             recording(RecordingEvent::kStarted),
                             recording(RecordingEvent::kFailed, RecordingFailure::kEncodeFailed)}));
    EXPECT_GT(rig_.recorder().stats().unmapped_frames, 0U);
}

TEST_F(VideoRecorderTest, StopsOnDeviceLoss) {
    rig_.run(0.5);
    rig_.recorder().start(kPath, VideoCanvas{});
    rig_.run(1.2);
    rig_.encoders_.video->fail_with = VideoIoError::kDeviceLost;
    rig_.run(0.2);
    EXPECT_EQ(reports(), (std::vector<RecorderReport>{
                             recording(RecordingEvent::kStarted),
                             recording(RecordingEvent::kFailed, RecordingFailure::kDeviceLost)}));
}

TEST_F(VideoRecorderTest, RefusesSecondStartWhileRecordingAndCanRecordAgainAfterStop) {
    rig_.run(0.5);
    rig_.recorder().start(kPath, VideoCanvas{});
    rig_.run(0.5);
    const std::string other = "/media/20261212-101501/01-Program.mp4";
    rig_.recorder().start(other, VideoCanvas{});
    rig_.run(0.5);
    rig_.recorder().stop();
    rig_.run(0.1);
    rig_.recorder().start(other, VideoCanvas{});
    rig_.run(1.0);
    rig_.recorder().stop();
    rig_.run(0.1);
    EXPECT_EQ(
        reports(),
        (std::vector<RecorderReport>{
            recording(RecordingEvent::kStarted),
            VideoRecordingReport{other, RecordingEvent::kFailed, RecordingFailure::kWriteFailed},
            recording(RecordingEvent::kStopped),
            VideoRecordingReport{other, RecordingEvent::kStarted, std::nullopt},
            VideoRecordingReport{other, RecordingEvent::kStopped, std::nullopt}}));
}

TEST_F(VideoRecorderTest, StopBeforeStartIsTakenCreatesNothingAndReportsStopped) {
    rig_.recorder().start(kPath, VideoCanvas{});
    rig_.recorder().stop();
    rig_.run(0.5);
    EXPECT_EQ(reports(), (std::vector<RecorderReport>{recording(RecordingEvent::kStopped)}));
    EXPECT_TRUE(rig_.storage_.files.empty());
}

TEST_F(VideoRecorderTest, RecoversCrashedRecordingAndClearsMarker) {
    rig_.run(0.5);
    rig_.recorder().start(kPath, VideoCanvas{});
    rig_.run(2.5);
    // 録画中に pa-video が落ちた: 書きかけの後ろと目印が残る。
    auto crashed = rig_.storage_.files.at(kPath)->bytes;
    const auto complete = crashed.size();
    crashed.insert(crashed.end(), {0x00, 0x00, 0x10, 0x00, 'm', 'o', 'o', 'f', 0x01});
    RecordingRig after;
    after.storage_.files[kPath] = std::make_shared<FakeFileContent>(FakeFileContent{crashed, true});
    after.storage_.markers.insert(kPath);
    after.recorder().recover(kPath);
    after.run(0.01);
    EXPECT_EQ(
        after.recorder().take_reports(),
        (std::vector<RecorderReport>{VideoRecoveryReport{kPath, RecoveryOutcome::kTruncated}}));
    EXPECT_EQ(after.storage_.files.at(kPath)->bytes.size(), complete);
    EXPECT_TRUE(after.storage_.markers.empty());
    // 見つからないファイルは失敗として知らせ、目印は残す（次の起動で試し直す）。
    after.storage_.markers.insert("/media/x/01-Program.mp4");
    after.recorder().recover("/media/x/01-Program.mp4");
    after.run(0.01);
    EXPECT_EQ(after.recorder().take_reports(),
              (std::vector<RecorderReport>{
                  VideoRecoveryReport{"/media/x/01-Program.mp4", RecoveryOutcome::kFailed}}));
    EXPECT_FALSE(after.storage_.markers.empty());
}

}  // namespace
}  // namespace vocroz::video
