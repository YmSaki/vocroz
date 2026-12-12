// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画ファイル（fragmented MP4）の時刻を使った計測を検証します。VOCROZ の録画の組み立て
// （video::RecordingMuxer）でフレームの落ちと音声の遅れを入れた録画ファイルを作り、そこから
// 変換したものと同じ Y4M と WAV を用意して、既知のずれが測れることを確かめます。
#include "mp4_timeline.h"

#include <fstream>

#include <gtest/gtest.h>

#include "vocroz/video/recording_muxer.h"

#include "av_sync_measurement.h"
#include "av_sync_pattern.h"
#include "wav_file.h"
#include "y4m_file.h"

namespace vocroz::tools {
namespace {
// 録画の時間の単位（48 kHz）と、30 fps の 1 フレームの長さ。
constexpr std::int64_t kRate = 48000;
constexpr std::int64_t kFrame = kRate / 30;
// エンジンのサンプル位置での録画の始まりと、音声のエンコーダーの先頭の遅れ。
constexpr std::int64_t kStart = 960'000;
constexpr std::uint32_t kPriming = 1024;

// 中身を持たない H.264 の Annex B（IDR は SPS と PPS を含む）。時刻だけを確かめるために使います。
video::EncodedVideoFrame frame(std::int64_t timestamp, bool idr) {
    std::vector<std::uint8_t> data;
    if (idr)
        data = {0, 0, 0, 1, 0x67, 0x64, 0x00, 0x28, 0xAC, 0, 0, 0, 1, 0x68, 0xEE, 0x3C};
    data.insert(data.end(), {0, 0, 0, 1, static_cast<std::uint8_t>(idr ? 0x65 : 0x41), 0x88});
    return video::EncodedVideoFrame{data, timestamp, idr};
}

class Mp4TimelineTest : public ::testing::Test {
protected:
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                (std::string("vocroz-Mp4TimelineTest-") +
                                 ::testing::UnitTest::GetInstance()->current_test_info()->name());
    Mp4TimelineTest() {
        std::filesystem::create_directories(dir);
    }
    ~Mp4TimelineTest() override {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

// dropped 番目のフレームが落ち（直前のフレームが 2 フレーム分表示される）、音声のトラックは
// 録画の始まりから audio_start_samples
// 遅れて始まる録画ファイルを書き、フレームの表示時刻を返します。
std::vector<double> write_recording(const std::filesystem::path& path, std::size_t frames,
                                    std::size_t dropped, std::int64_t audio_start_samples) {
    video::RecordingMuxer muxer(
        video::RecordingMuxerSettings{video::Size{320, 240}, 30, 1'000'000, 128'000, kPriming});
    std::vector<std::uint8_t> bytes;
    const auto keep = [&bytes](const std::optional<video::RecordingChunk>& chunk) {
        if (chunk)
            bytes.insert(bytes.end(), chunk->bytes.begin(), chunk->bytes.end());
    };
    // 音声のトラックの最初のサンプル（復号の位置）は、録画の始まりから audio_start_samples 後。
    // その前の音声は録画に残らなかった（エンジンが捨てた）とする。
    for (std::int64_t t = kStart + audio_start_samples;
         t < kStart + static_cast<std::int64_t>(frames) * kFrame; t += 1024)
        muxer.add_audio(video::EncodedAudioFrame{std::vector<std::uint8_t>(4, 0x21), t, 1024});
    std::vector<double> times;
    for (std::size_t i = 0; i < frames; ++i) {
        if (i == dropped)
            continue;
        keep(muxer.add_video(frame(kStart + static_cast<std::int64_t>(i) * kFrame, i % 30 == 0))
                 .value());
        times.push_back(static_cast<double>(i) * 1000.0 / 30.0);
    }
    keep(muxer.finish());
    std::ofstream(path, std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    return times;
}

TEST_F(Mp4TimelineTest, ReadsFramePresentationTimesAndAudioStart) {
    const auto path = dir / "rec.mp4";
    const auto expected = write_recording(path, 90, 20, 480);
    const auto times = read_mp4_media_times(path);
    ASSERT_TRUE(times);
    ASSERT_EQ(times.value().video_frame_ms.size(), expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i)
        EXPECT_NEAR(times.value().video_frame_ms[i], expected[i], 1e-6) << i;
    // 先頭の遅れは編集リストで飛ばし、音声の始まりは録画の始まりから 10 ms。
    EXPECT_NEAR(times.value().audio_start_ms, 10.0, 1e-6);
}

TEST_F(Mp4TimelineTest, RejectsUnreadableFiles) {
    EXPECT_EQ(read_mp4_media_times(dir / "absent.mp4").error(), Mp4TimelineError::kUnreadable);
    std::ofstream(dir / "text.mp4") << "not a recording";
    EXPECT_EQ(read_mp4_media_times(dir / "text.mp4").error(), Mp4TimelineError::kUnreadable);
    EXPECT_EQ(media_times_of(video::Fmp4Timeline{}).error(), Mp4TimelineError::kMissingTrack);
}

// 変換した Y4M と WAV では失われるフレームの落ちと音声の遅れを、録画ファイルの時刻で補って
// 既知のずれ（音声が 40 ms 遅れ）を測ります。
TEST_F(Mp4TimelineTest, MeasuresKnownOffsetThroughDroppedFrameAndLateAudio) {
    AvSyncPattern p;
    p.fps = 30;
    p.width = 4;
    p.height = 2;
    p.seconds = 5;
    p.audio_offset_ms = 40;
    ASSERT_TRUE(validate(p));
    const std::size_t frames = static_cast<std::size_t>(p.seconds * p.fps);
    // 1 回目の光（30 番目のフレームから）と 2 回目の光の間のフレームを落とし、音声は 10 ms
    // 遅れて始める。
    const std::size_t dropped = 45;
    const auto mp4 = dir / "rec.mp4";
    write_recording(mp4, frames, dropped, 480);
    auto lumas = generate_frame_lumas(p);
    lumas.erase(lumas.begin() + static_cast<std::ptrdiff_t>(dropped));
    auto audio = generate_audio(p);
    audio.erase(audio.begin(), audio.begin() + 480);
    const auto v = dir / "v.y4m";
    const auto a = dir / "a.wav";
    ASSERT_TRUE(write_y4m_flat(v, lumas, p.width, p.height, p.fps));
    ASSERT_TRUE(write_wav_mono16(a, audio, p.sample_rate));
    const auto times = read_mp4_media_times(mp4);
    ASSERT_TRUE(times);
    const auto measured = measure_files(v, a, {}, &times.value());
    ASSERT_TRUE(measured);
    EXPECT_EQ(measured.value().report.unmatched_video, 0U);
    EXPECT_NEAR(measured.value().stats.min_ms, 40.0, 0.5);
    EXPECT_NEAR(measured.value().stats.max_ms, 40.0, 0.5);
    // 録画ファイルの時刻を使わなければ、落ちたフレームの後ろと音声の始まりの分だけずれて見える。
    const auto naive = measure_files(v, a, {});
    ASSERT_TRUE(naive);
    EXPECT_GT(naive.value().stats.max_ms - naive.value().stats.min_ms, 20.0);
    // フレームの数が合わない（変換でフレームが増減した）なら測らない。
    lumas.push_back(0);
    ASSERT_TRUE(write_y4m_flat(v, lumas, p.width, p.height, p.fps));
    EXPECT_EQ(measure_files(v, a, {}, &times.value()).error(),
              AvSyncMeasurementError::kFrameCountMismatch);
}
}  // namespace
}  // namespace vocroz::tools
