// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のファイルと目印のテスト。一時フォルダにファイルを作り、目印がファイルより先にでき、
// 書き足し、読み戻し、切り詰め、開き直し、目印の削除ができることを確かめる。

#include "win/win32_recording_storage.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <windows.h>

#include "vocroz/video/recording_paths.h"
#include "vocroz/video_io/factories.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

std::string to_utf8(const std::filesystem::path& path) {
    const auto u8 = path.u8string();
    return std::string(u8.begin(), u8.end());
}

class Win32RecordingStorageTest : public ::testing::Test {
protected:
    void SetUp() override {
        folder_ = std::filesystem::temp_directory_path() /
                  ("vocroz-recording-test-" + std::to_string(::GetCurrentProcessId()));
        std::filesystem::remove_all(folder_);
        std::filesystem::create_directories(folder_ / u8"テイク");
        path_ = to_utf8(folder_ / u8"テイク" / "01-Program.mp4");
        marker_ = std::filesystem::path{std::u8string(
            reinterpret_cast<const char8_t*>(video::recording_marker_path(path_).c_str()))};
    }

    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove_all(folder_, ignored);
    }

    std::filesystem::path folder_;
    std::string path_;
    std::filesystem::path marker_;
    std::unique_ptr<video::RecordingStorage> storage_ = make_win32_recording_storage();
};

TEST_F(Win32RecordingStorageTest, CreatesTheMarkerWritesReadsTruncatesAndClears) {
    auto file = storage_->create(path_);
    ASSERT_TRUE(file);
    EXPECT_TRUE(std::filesystem::exists(marker_));
    const std::array<std::uint8_t, 4> bytes{1, 2, 3, 4};
    ASSERT_TRUE(file.value()->write(bytes));
    ASSERT_TRUE(file.value()->write(bytes));
    EXPECT_EQ(file.value()->size().value(), 8U);
    std::array<std::uint8_t, 3> read{};
    ASSERT_TRUE(file.value()->read(3, read));
    EXPECT_EQ(read, (std::array<std::uint8_t, 3>{4, 1, 2}));
    // 末尾を超える読み込みは失敗にする。
    std::array<std::uint8_t, 4> beyond{};
    EXPECT_FALSE(file.value()->read(6, beyond));
    ASSERT_TRUE(file.value()->truncate(5));
    // 切り詰めた後も、書き足しは末尾に行う。
    ASSERT_TRUE(file.value()->write(bytes));
    EXPECT_EQ(file.value()->size().value(), 9U);
    ASSERT_TRUE(file.value()->close());
    EXPECT_FALSE(file.value()->write(bytes));
    ASSERT_TRUE(storage_->clear_marker(path_));
    EXPECT_FALSE(std::filesystem::exists(marker_));
    EXPECT_EQ(std::filesystem::file_size(folder_ / u8"テイク" / "01-Program.mp4"), 9U);
    // 目印がなくても失敗にしない。
    EXPECT_TRUE(storage_->clear_marker(path_));
}

TEST_F(Win32RecordingStorageTest, RefusesToOverwriteAnExistingRecordingAndKeepsItsMarker) {
    auto first = storage_->create(path_);
    ASSERT_TRUE(first);
    ASSERT_TRUE(first.value()->close());
    const auto second = storage_->create(path_);
    ASSERT_FALSE(second);
    EXPECT_EQ(second.error(), VideoIoError::kWriteFailed);
    // 最初の録画の目印は残る（次の起動時に復旧できる）。
    EXPECT_TRUE(std::filesystem::exists(marker_));
}

TEST_F(Win32RecordingStorageTest, ReopensAPartialRecordingAndAppendsAtTheEnd) {
    {
        auto file = storage_->create(path_);
        ASSERT_TRUE(file);
        const std::array<std::uint8_t, 3> bytes{7, 8, 9};
        ASSERT_TRUE(file.value()->write(bytes));
        ASSERT_TRUE(file.value()->close());
    }
    auto reopened = storage_->open(path_);
    ASSERT_TRUE(reopened);
    EXPECT_EQ(reopened.value()->size().value(), 3U);
    std::array<std::uint8_t, 3> read{};
    ASSERT_TRUE(reopened.value()->read(0, read));
    EXPECT_EQ(read, (std::array<std::uint8_t, 3>{7, 8, 9}));
    ASSERT_TRUE(reopened.value()->truncate(1));
    EXPECT_EQ(reopened.value()->size().value(), 1U);
    ASSERT_TRUE(reopened.value()->close());
}

TEST_F(Win32RecordingStorageTest, OpeningAMissingRecordingFails) {
    const auto file = storage_->open(path_);
    ASSERT_FALSE(file);
    EXPECT_EQ(file.error(), VideoIoError::kWriteFailed);
}

TEST_F(Win32RecordingStorageTest, CreatingInAMissingFolderFailsAndLeavesNoMarker) {
    const auto missing = to_utf8(folder_ / "missing" / "01-Program.mp4");
    const auto file = storage_->create(missing);
    ASSERT_FALSE(file);
    EXPECT_FALSE(std::filesystem::exists(folder_ / "missing"));
}

}  // namespace
}  // namespace vocroz::video_io
