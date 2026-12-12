// SPDX-License-Identifier: AGPL-3.0-only
//
// video_recording_files の単体テスト。テイクのフォルダの作成と録画のファイルのパス、起動時に
// 目印（.partial）から閉じられなかった録画を探すことを、一時フォルダで確かめる。

#include "video_recording_files.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/video/recording_paths.h"

#include "support/temp_directory.h"
#include "utf8_path.h"

namespace vocroz::engine {
namespace {

namespace cp = control_protocol;

void touch(const std::filesystem::path& file) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream(file) << "x";
}

TEST(VideoRecordingFilesTest, MakesTakeFolderAndProgramFilePath) {
    TempDirectory temp;
    const auto media = temp.path() / "media";
    const auto target =
        make_video_recording_target(path_utf8(media), std::chrono::system_clock::now());
    ASSERT_TRUE(target);
    const auto folder = media / utf8_path(target.value().take);
    EXPECT_TRUE(std::filesystem::is_directory(folder));
    EXPECT_EQ(utf8_path(target.value().path), std::filesystem::absolute(folder) / "01-Program.mp4");
    EXPECT_TRUE(video::is_valid_recording_path(target.value().path));
    // ファイルは pa-video が作る。
    EXPECT_FALSE(std::filesystem::exists(utf8_path(target.value().path)));
}

TEST(VideoRecordingFilesTest, SecondTakeInTheSameSecondGetsItsOwnFolder) {
    TempDirectory temp;
    const auto now = std::chrono::system_clock::now();
    const auto first = make_video_recording_target(path_utf8(temp.path()), now);
    const auto second = make_video_recording_target(path_utf8(temp.path()), now);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    EXPECT_NE(first.value().take, second.value().take);
    EXPECT_NE(first.value().path, second.value().path);
}

TEST(VideoRecordingFilesTest, FolderThatIsAFileIsUnavailable) {
    TempDirectory temp;
    const auto blocked = temp.path() / "file";
    touch(blocked);
    const auto target =
        make_video_recording_target(path_utf8(blocked), std::chrono::system_clock::now());
    ASSERT_FALSE(target);
    EXPECT_EQ(target.error(), cp::VideoRecorderResult::kFolderUnavailable);
}

TEST(VideoRecordingFilesTest, EmptyFolderIsUnavailable) {
    const auto target = make_video_recording_target("", std::chrono::system_clock::now());
    ASSERT_FALSE(target);
    EXPECT_EQ(target.error(), cp::VideoRecorderResult::kFolderUnavailable);
}

TEST(VideoRecordingFilesTest, FindsMarkersInTakeFoldersOnly) {
    TempDirectory temp;
    const auto media = temp.path();
    touch(media / "20261212-101500" / "01-Program.mp4");
    touch(media / "20261212-101500" / "01-Program.mp4.partial");
    touch(media / "20261212-090000" / "01-Program.mp4.partial");
    // 正常に閉じた録画（目印がない）は対象にしない。
    touch(media / "20261212-110000" / "01-Program.mp4");
    // 録音のテイクや、別の名前の目印、深いフォルダは見ない。
    touch(media / "20261212-120000" / "01.wav");
    touch(media / "20261212-130000" / "other.mp4.partial");
    touch(media / "deep" / "20261212-140000" / "01-Program.mp4.partial");
    // メディアフォルダの直下の目印はテイクのフォルダの中ではないので見ない。
    touch(media / "01-Program.mp4.partial");

    const auto root = std::filesystem::absolute(media);
    EXPECT_EQ(find_interrupted_recordings(path_utf8(media)),
              (std::vector<std::string>{
                  path_utf8(root / "20261212-090000" / "01-Program.mp4"),
                  path_utf8(root / "20261212-101500" / "01-Program.mp4"),
              }));
}

TEST(VideoRecordingFilesTest, MissingOrEmptyFolderFindsNothing) {
    TempDirectory temp;
    EXPECT_TRUE(find_interrupted_recordings(path_utf8(temp.path() / "missing")).empty());
    EXPECT_TRUE(find_interrupted_recordings("").empty());
}

}  // namespace
}  // namespace vocroz::engine
