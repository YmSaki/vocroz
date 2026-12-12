// SPDX-License-Identifier: AGPL-3.0-only
//
// 異常終了した録画の復旧（truncate_to_last_fragment）の単体テスト。録画中に強制終了したときの
// ファイルを、書いた途中のどの位置で切れたものとしても作り、切り詰めた後のファイルが最後の
// 完全なフラグメントまでを再生できる形になることを確かめる。

#include "vocroz/video/recording_recovery.h"

#include <gtest/gtest.h>

#include "vocroz/video/fmp4_reader.h"
#include "vocroz/video/recording_muxer.h"

#include "fakes/fake_recording_file.h"
#include "support/h264_samples.h"

namespace vocroz::video {
namespace {

constexpr std::int64_t kFrame = kVideoTimescale / 30;

// 3 秒分（IDR は 1 秒ごと）を組み立て、正常に閉じる前のバイト列を返す。
std::vector<std::uint8_t> crashed_recording() {
    RecordingMuxer muxer(RecordingMuxerSettings{Size{1280, 720}, 30, 4'000'000, 256'000, 1024});
    std::vector<std::uint8_t> file;
    // 音声の入力の位置。先頭の遅れ（1024）の分、圧縮フレームの時刻は入力より前になる。
    std::int64_t audio_input = 48'000;
    for (std::int64_t i = 0; i < 90; ++i) {
        const auto ts = 48'000 + i * kFrame;
        while (audio_input < ts + kFrame) {
            muxer.add_audio(
                EncodedAudioFrame{std::vector<std::uint8_t>(16, 0x21), audio_input - 1024, 1024});
            audio_input += 1024;
        }
        auto chunk =
            muxer.add_video(test::video_frame(ts, i % 30 == 0, static_cast<std::uint8_t>(i)));
        EXPECT_TRUE(chunk);
        if (chunk && chunk.value()) {
            file.insert(file.end(), chunk.value()->bytes.begin(), chunk.value()->bytes.end());
        }
    }
    return file;
}

TEST(RecordingRecoveryTest, TruncatesCrashedFileAtAnyPointToPlayableFragments) {
    const auto full = crashed_recording();
    const auto layout = scan_fmp4(full.size(), make_memory_read_at(full));
    ASSERT_TRUE(layout);
    ASSERT_EQ(layout.value().fragments, 2U);
    ASSERT_EQ(layout.value().complete_bytes, full.size());
    // 3 つ目のフラグメントを書いている途中で落ちたファイル（書きかけの長さを変えて試す）。
    const std::vector<std::uint8_t> partial_fragment(200, 0x00);
    for (std::size_t cut = 1; cut < partial_fragment.size(); cut += 37) {
        auto content = std::make_shared<FakeFileContent>();
        content->bytes = full;
        content->bytes.insert(content->bytes.end(), partial_fragment.begin(),
                              partial_fragment.begin() + static_cast<std::ptrdiff_t>(cut));
        FakeRecordingFile file(content);
        EXPECT_EQ(truncate_to_last_fragment(file), RecoveryOutcome::kTruncated) << cut;
        EXPECT_EQ(content->bytes, full) << cut;
        EXPECT_TRUE(content->closed);
        // 切り詰めたファイルは、すべてのフラグメントを読め、映像は IDR から始まる。
        const auto timeline =
            read_fmp4_timeline(content->bytes.size(), make_memory_read_at(content->bytes));
        ASSERT_TRUE(timeline);
        const auto* video = timeline.value().find(kFmp4VideoHandler);
        ASSERT_EQ(video->samples.size(), 60U);
        EXPECT_TRUE(video->samples.front().sync);
    }
}

TEST(RecordingRecoveryTest, TruncatesInsideLastMdat) {
    auto full = crashed_recording();
    const auto before = scan_fmp4(full.size(), make_memory_read_at(full)).value();
    // 2 つ目のフラグメントの mdat の途中で切れた。1 つ目までを残す。
    full.resize(full.size() - 3);
    auto content = std::make_shared<FakeFileContent>();
    content->bytes = full;
    FakeRecordingFile file(content);
    EXPECT_EQ(truncate_to_last_fragment(file), RecoveryOutcome::kTruncated);
    const auto after = scan_fmp4(content->bytes.size(), make_memory_read_at(content->bytes));
    ASSERT_TRUE(after);
    EXPECT_EQ(after.value().fragments, before.fragments - 1);
    EXPECT_EQ(after.value().complete_bytes, content->bytes.size());
}

TEST(RecordingRecoveryTest, LeavesCompleteFileAsIs) {
    const auto full = crashed_recording();
    auto content = std::make_shared<FakeFileContent>();
    content->bytes = full;
    FakeRecordingFile file(content);
    EXPECT_EQ(truncate_to_last_fragment(file), RecoveryOutcome::kComplete);
    EXPECT_EQ(content->bytes, full);
}

TEST(RecordingRecoveryTest, LeavesFileWithoutHeaderUntouched) {
    auto content = std::make_shared<FakeFileContent>();
    content->bytes = {0x00, 0x00, 0x00, 0x18, 'f', 't', 'y', 'p'};
    FakeRecordingFile file(content);
    EXPECT_EQ(truncate_to_last_fragment(file), RecoveryOutcome::kUnreadable);
    EXPECT_EQ(content->bytes.size(), 8U);
}

TEST(RecordingRecoveryTest, ReportsFailureWhenFileCannotBeRead) {
    FakeRecordingFile file;
    ASSERT_TRUE(file.close());
    EXPECT_EQ(truncate_to_last_fragment(file), RecoveryOutcome::kFailed);
}

}  // namespace
}  // namespace vocroz::video
