// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のファイルの中身の組み立て（RecordingMuxer）と、録画の音声のブロックの扱い
// （plan_recording_audio）の単体テスト。組み立てたファイルは読み取り（read_fmp4_timeline）で
// 読み戻して、映像と音声の時刻を確かめる。

#include "vocroz/video/recording_muxer.h"

#include <gtest/gtest.h>

#include "vocroz/video/fmp4_reader.h"

#include "support/h264_samples.h"

namespace vocroz::video {
namespace {

using test::video_frame;

// 30 fps の 1 フレームの長さ（kVideoTimescale の刻み）。
constexpr std::int64_t kFrame = kVideoTimescale / 30;
// 録画を始めるエンジンのサンプル位置（エンジンの起動からの経過）。
constexpr std::int64_t kStart = 480'000;

EncodedAudioFrame audio_frame(std::int64_t timestamp, std::uint32_t duration = 1024) {
    return EncodedAudioFrame{std::vector<std::uint8_t>(8, 0x21), timestamp, duration};
}

RecordingMuxerSettings settings(std::uint32_t priming = 0) {
    return RecordingMuxerSettings{Size{1920, 1080}, 30, 8'000'000, 256'000, priming};
}

class RecordingMuxerTest : public ::testing::Test {
protected:
    void add(const EncodedVideoFrame& frame) {
        auto chunk = muxer_.add_video(frame);
        ASSERT_TRUE(chunk);
        if (chunk.value()) {
            file_.insert(file_.end(), chunk.value()->bytes.begin(), chunk.value()->bytes.end());
            durations_.push_back(chunk.value()->duration);
        }
    }

    void finish() {
        if (auto chunk = muxer_.finish()) {
            file_.insert(file_.end(), chunk->bytes.begin(), chunk->bytes.end());
            durations_.push_back(chunk->duration);
        }
    }

    Fmp4Timeline timeline() const {
        auto read = read_fmp4_timeline(file_.size(), make_memory_read_at(file_));
        EXPECT_TRUE(read);
        return read ? read.value() : Fmp4Timeline{};
    }

    RecordingMuxer muxer_{settings()};
    std::vector<std::uint8_t> file_;
    std::vector<std::int64_t> durations_;
};

TEST_F(RecordingMuxerTest, StartsAtFirstIdrWithParameterSets) {
    add(video_frame(kStart - kFrame, false));
    EXPECT_TRUE(file_.empty());
    EXPECT_FALSE(muxer_.start_position());
    add(video_frame(kStart, true));
    EXPECT_EQ(muxer_.start_position(), kStart);
    // 頭（ftyp と moov）だけで、映像の長さはまだ運ばない。
    ASSERT_EQ(durations_.size(), 1U);
    EXPECT_EQ(durations_[0], 0);
    EXPECT_EQ(muxer_.stats().dropped_video, 1U);
    const auto layout = scan_fmp4(file_.size(), make_memory_read_at(file_));
    ASSERT_TRUE(layout);
    EXPECT_EQ(layout.value().fragments, 0U);
}

TEST_F(RecordingMuxerTest, CutsFragmentAtEachIdrAndExtendsDurationOverDroppedFrames) {
    add(video_frame(kStart, true));
    add(video_frame(kStart + kFrame, false));
    // 1 枚がエンコーダーの待ち行列で捨てられた（kStart + 2 * kFrame がない）。
    add(video_frame(kStart + 3 * kFrame, false));
    add(video_frame(kStart + 4 * kFrame, true));
    ASSERT_EQ(durations_.size(), 2U);
    EXPECT_EQ(durations_[1], 4 * kFrame);
    add(video_frame(kStart + 5 * kFrame, false));
    finish();
    const auto t = timeline();
    const auto* video = t.find(kFmp4VideoHandler);
    ASSERT_NE(video, nullptr);
    ASSERT_EQ(video->samples.size(), 5U);
    EXPECT_EQ(video->samples[0].decode_time, 0U);
    EXPECT_EQ(video->samples[1].duration, static_cast<std::uint32_t>(2 * kFrame));
    EXPECT_EQ(video->samples[2].decode_time, static_cast<std::uint64_t>(3 * kFrame));
    EXPECT_TRUE(video->samples[3].sync);
    // 最後のフレームの長さはフレームレートの 1 フレーム。
    EXPECT_EQ(video->samples[4].duration, static_cast<std::uint32_t>(kFrame));
    EXPECT_EQ(muxer_.stats().fragments, 2U);
    const auto layout = scan_fmp4(file_.size(), make_memory_read_at(file_));
    ASSERT_TRUE(layout);
    EXPECT_TRUE(layout.value().finished);
}

TEST_F(RecordingMuxerTest, DropsVideoWhoseTimestampDoesNotAdvance) {
    add(video_frame(kStart, true));
    add(video_frame(kStart, false));
    add(video_frame(kStart - 10, false));
    add(video_frame(kStart + kFrame, false));
    finish();
    EXPECT_EQ(muxer_.stats().dropped_video, 2U);
    EXPECT_EQ(timeline().find(kFmp4VideoHandler)->samples.size(), 2U);
}

TEST(RecordingMuxerAudioTest, WritesAudioRelativeToRecordingStartWithPrimingSkippedByEditList) {
    RecordingMuxer muxer(settings(1024));
    std::vector<std::uint8_t> file;
    const auto keep = [&file](const std::optional<RecordingChunk>& chunk) {
        ASSERT_TRUE(chunk);
        file.insert(file.end(), chunk->bytes.begin(), chunk->bytes.end());
    };
    // 録画の始まりより前の音声は捨てる。始まりの位置から入力した音声は、先頭の遅れの分だけ
    // 前の kStart - 1024 を復号の位置として返ってくる。
    muxer.add_audio(audio_frame(kStart - 4096));
    keep(muxer.add_video(video_frame(kStart, true)).value());
    muxer.add_audio(audio_frame(kStart - 1024));
    muxer.add_audio(audio_frame(kStart));
    muxer.add_audio(audio_frame(kStart + 1024));
    keep(muxer.add_video(video_frame(kStart + 30 * kFrame, true)).value());
    muxer.add_audio(audio_frame(kStart + 2048));
    keep(muxer.finish());
    const auto t = read_fmp4_timeline(file.size(), make_memory_read_at(file));
    ASSERT_TRUE(t);
    const auto* audio = t.value().find(kFmp4SoundHandler);
    ASSERT_NE(audio, nullptr);
    // 表示の時刻 0（録画の始まり）は、メディアの時刻 1024（先頭の遅れの後）。
    EXPECT_EQ(audio->media_start, 1024);
    ASSERT_EQ(audio->samples.size(), 4U);
    EXPECT_EQ(audio->samples[0].decode_time, 0U);
    EXPECT_EQ(audio->samples[3].decode_time, 3U * 1024);
    EXPECT_EQ(muxer.stats().dropped_audio, 1U);
    EXPECT_EQ(muxer.stats().audio_samples, 4U);
}

TEST_F(RecordingMuxerTest, PutsLateAudioIntoNextFragmentAndSplitsAtDiscontinuity) {
    add(video_frame(kStart, true));
    muxer_.add_audio(audio_frame(kStart));
    add(video_frame(kStart + 3 * kFrame, true));
    // 前のフラグメントの区間の音声が、区切りの後に届いた。
    muxer_.add_audio(audio_frame(kStart + 1024));
    // 途切れ（4096 から 8192 の音声がない）。後ろは次のフラグメントで新しい時刻から書く。
    muxer_.add_audio(audio_frame(kStart + 8192));
    add(video_frame(kStart + 6 * kFrame, true));
    finish();
    // find() は読み取った結果の中を指すので、結果を変数に持ってから探す。
    const auto t = timeline();
    const auto* audio = t.find(kFmp4SoundHandler);
    ASSERT_NE(audio, nullptr);
    ASSERT_EQ(audio->samples.size(), 3U);
    EXPECT_EQ(audio->samples[1].decode_time, 1024U);
    EXPECT_EQ(audio->samples[2].decode_time, 8192U);
}

TEST_F(RecordingMuxerTest, FailsWhenIdrNeverComes) {
    add(video_frame(kStart, true));
    auto result = muxer_.add_video(video_frame(kStart + kFrame, false));
    ASSERT_TRUE(result);
    const std::int64_t late =
        kStart + RecordingMuxer::kMaxFragmentSeconds * kVideoTimescale + kFrame;
    EXPECT_EQ(muxer_.add_video(video_frame(late, false)).error(),
              RecordingMuxError::kFragmentTooLong);
}

TEST_F(RecordingMuxerTest, FinishWithoutStartWritesNothing) {
    muxer_.add_audio(audio_frame(0));
    EXPECT_FALSE(muxer_.finish());
    // 終えた後は何も足さない。
    auto result = muxer_.add_video(video_frame(kStart, true));
    ASSERT_TRUE(result);
    EXPECT_FALSE(result.value());
}

TEST_F(RecordingMuxerTest, DropsOldestAudioWhenVideoDoesNotCome) {
    add(video_frame(kStart, true));
    const std::int64_t frames = RecordingMuxer::kMaxPendingAudioSeconds * kVideoTimescale / 1024;
    for (std::int64_t i = 0; i < frames + 5; ++i) {
        muxer_.add_audio(audio_frame(kStart + i * 1024));
    }
    // 上限に収まる frames 個を残し、超えた 5 個を古いものから捨てる。
    EXPECT_EQ(muxer_.stats().dropped_audio, 5U);
}

TEST(RecordingAudioPlanTest, FillsGapsWithSilenceAndSkipsOverlap) {
    EXPECT_EQ(plan_recording_audio(1000, 1000, 480), (RecordingAudioPlan{0, 0, 480, false}));
    EXPECT_EQ(plan_recording_audio(1000, 1960, 480), (RecordingAudioPlan{960, 0, 480, false}));
    EXPECT_EQ(plan_recording_audio(1000, 900, 480), (RecordingAudioPlan{0, 100, 380, false}));
    EXPECT_EQ(plan_recording_audio(1000, 100, 480), (RecordingAudioPlan{0, 480, 0, false}));
    const auto broken = plan_recording_audio(0, kMaxRecordingSilenceFrames + 1, 480);
    EXPECT_TRUE(broken.broken);
    EXPECT_EQ(broken.take_frames, 0U);
}

}  // namespace
}  // namespace vocroz::video
