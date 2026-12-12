// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のファイルの名前と目印の約束（recording_paths）の単体テスト。

#include "vocroz/video/recording_paths.h"

#include <string>

#include <gtest/gtest.h>

namespace vocroz::video {
namespace {

TEST(RecordingPathsTest, AcceptsOnlyMp4PathsWithinLimit) {
    EXPECT_TRUE(is_valid_recording_path("C:\\media\\20261212-101500\\01-Program.mp4"));
    EXPECT_FALSE(is_valid_recording_path(""));
    EXPECT_FALSE(is_valid_recording_path(".mp4"));
    EXPECT_FALSE(is_valid_recording_path("C:\\media\\take\\01-Program.wav"));
    EXPECT_FALSE(is_valid_recording_path(std::string("C:\\a\0b.mp4", 11)));
    EXPECT_FALSE(is_valid_recording_path(std::string(kMaxRecordingPathBytes, 'a') + ".mp4"));
}

TEST(RecordingPathsTest, MarkerPathRoundTrips) {
    const std::string path = "/media/20261212-101500/01-Program.mp4";
    const auto marker = recording_marker_path(path);
    EXPECT_EQ(marker, path + ".partial");
    EXPECT_EQ(recording_path_of_marker(marker), path);
    EXPECT_EQ(recording_path_of_marker("/media/take/01-Program.mp4"), "");
    EXPECT_EQ(recording_path_of_marker("/media/take/notes.txt.partial"), "");
}

}  // namespace
}  // namespace vocroz::video
