// SPDX-License-Identifier: AGPL-3.0-only
//
// 試験パターンの生成と計測の契約を検証します。
#include "av_sync_measurement.h"

#include <algorithm>
#include <cstddef>
#include <optional>

#include <gtest/gtest.h>

#include "av_sync_pattern.h"
#include "wav_file.h"
#include "y4m_file.h"
namespace vocroz::tools {
namespace {
class AvSyncMeasurementTest : public ::testing::Test {
protected:
    std::filesystem::path dir = std::filesystem::temp_directory_path() /
                                (std::string("vocroz-AvSyncMeasurementTest-") +
                                 ::testing::UnitTest::GetInstance()->current_test_info()->name());
    AvSyncMeasurementTest() {
        std::filesystem::create_directories(dir);
    }
    ~AvSyncMeasurementTest() override {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};
// 既知のずれとファイル別のエラーを確認します。
TEST_F(AvSyncMeasurementTest, MeasuresGeneratedFiles) {
    auto v = dir / "v";
    auto a = dir / "a";
    EXPECT_EQ(measure_files(v, a, {}).error(), AvSyncMeasurementError::kVideoFile);
    for (int offset : {40, -25}) {
        AvSyncPattern p;
        p.width = 4;
        p.height = 2;
        p.audio_offset_ms = offset;
        ASSERT_TRUE(write_y4m_flat(v, generate_frame_lumas(p), p.width, p.height, p.fps));
        EXPECT_EQ(measure_files(v, dir / "absent", {}).error(), AvSyncMeasurementError::kAudioFile);
        ASSERT_TRUE(write_wav_mono16(a, generate_audio(p), p.sample_rate));
        auto r = measure_files(v, a, {});
        ASSERT_TRUE(r);
        EXPECT_NEAR(r.value().stats.median_ms, offset, 0.5);
        EXPECT_EQ(r.value().stats.count, 9U);
        EXPECT_EQ(r.value().report.unmatched_video, 0U);
        EXPECT_EQ(r.value().report.unmatched_audio, 0U);
    }
}
// 区間を指定すると、その区間の光の組だけを数えます。前半と後半でずれの違う音声を作り、
// 最初と最後の区間（負の値で最後から数える）がそれぞれのずれを返すことを確かめます。
TEST_F(AvSyncMeasurementTest, MeasuresOnlyTheRequestedWindow) {
    auto v = dir / "v";
    auto a = dir / "a";
    AvSyncPattern early;
    early.width = 4;
    early.height = 2;
    early.audio_offset_ms = 40;
    AvSyncPattern late = early;
    late.audio_offset_ms = -25;
    ASSERT_TRUE(
        write_y4m_flat(v, generate_frame_lumas(early), early.width, early.height, early.fps));
    // 5.5 秒で後半の音声に切り替えます。5 秒目の光は前半のずれ、6 秒目からは後半のずれです。
    auto samples = generate_audio(early);
    const auto late_samples = generate_audio(late);
    const std::size_t splice = static_cast<std::size_t>(early.sample_rate) * 11 / 2;
    std::copy(late_samples.begin() + static_cast<std::ptrdiff_t>(splice), late_samples.end(),
              samples.begin() + static_cast<std::ptrdiff_t>(splice));
    ASSERT_TRUE(write_wav_mono16(a, samples, early.sample_rate));

    auto first = measure_files(v, a, {}, nullptr, AvSyncWindow{0, 5});
    ASSERT_TRUE(first);
    EXPECT_EQ(first.value().stats.count, 4U);  // 1〜4 秒目
    EXPECT_NEAR(first.value().stats.median_ms, 40, 0.5);

    auto last = measure_files(v, a, {}, nullptr, AvSyncWindow{-4, std::nullopt});
    ASSERT_TRUE(last);
    EXPECT_EQ(last.value().stats.count, 4U);  // 6〜9 秒目
    EXPECT_NEAR(last.value().stats.median_ms, -25, 0.5);

    auto whole = measure_files(v, a, {});
    ASSERT_TRUE(whole);
    EXPECT_EQ(whole.value().stats.count, 9U);
}
}  // namespace
}  // namespace vocroz::tools
