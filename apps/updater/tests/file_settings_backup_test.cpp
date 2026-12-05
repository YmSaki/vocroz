// SPDX-License-Identifier: AGPL-3.0-only
//
// FileSettingsBackup の単体テスト。実際の一時フォルダで、親機と子機の設定ファイルを退避して戻す。

#include "win/file_settings_backup.h"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

#include <gtest/gtest.h>

#include "vocroz/persistence/constants.h"

#include "updater_constants.h"

namespace vocroz::updater::win {
namespace {

namespace fs = std::filesystem;

void write_text(const fs::path& path, std::string_view text) {
    std::ofstream out{path, std::ios::binary | std::ios::trunc};
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string read_text(const fs::path& path) {
    std::ifstream in{path, std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
}

class FileSettingsBackupTest : public ::testing::Test {
protected:
    FileSettingsBackupTest() {
        static std::atomic<int> counter{0};
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        data_dir_ = fs::temp_directory_path() / ("vocroz-updater-" + std::string{info->name()} +
                                                 "-" + std::to_string(counter++));
        fs::remove_all(data_dir_);
        fs::create_directories(data_dir_);
    }
    ~FileSettingsBackupTest() override {
        std::error_code ignored;
        fs::remove_all(data_dir_, ignored);
    }

    [[nodiscard]] fs::path host_file() const {
        return data_dir_ / persistence::kHostSettingsFileName;
    }
    [[nodiscard]] fs::path client_file() const {
        return data_dir_ / persistence::kClientSettingsFileName;
    }

    fs::path data_dir_;
};

TEST_F(FileSettingsBackupTest, RestoresBothSettingsFilesAfterTheyChange) {
    write_text(host_file(), "host-old");
    write_text(client_file(), "client-old");
    FileSettingsBackup backup{data_dir_};
    ASSERT_TRUE(backup.backup());

    // 新しい版が設定を書き換えた後でロールバックする場面。
    write_text(host_file(), "host-new");
    write_text(client_file(), "client-new");
    EXPECT_TRUE(backup.restore());

    EXPECT_EQ(read_text(host_file()), "host-old");
    EXPECT_EQ(read_text(client_file()), "client-old");
}

TEST_F(FileSettingsBackupTest, BacksUpOnlyTheExistingFileWhenOneIsMissing) {
    write_text(client_file(), "client-old");
    FileSettingsBackup backup{data_dir_};
    ASSERT_TRUE(backup.backup());

    write_text(client_file(), "client-new");
    EXPECT_TRUE(backup.restore());

    EXPECT_EQ(read_text(client_file()), "client-old");
    EXPECT_FALSE(fs::exists(host_file()));
}

TEST_F(FileSettingsBackupTest, SucceedsWithoutAnySettingsFile) {
    FileSettingsBackup backup{data_dir_};
    EXPECT_TRUE(backup.backup());
    EXPECT_TRUE(backup.restore());
    EXPECT_FALSE(fs::exists(host_file()));
    EXPECT_FALSE(fs::exists(client_file()));
}

TEST_F(FileSettingsBackupTest, IgnoresStaleBackupOfFileThatNoLongerExists) {
    // 前回の更新で退避した親機の設定が残っていても、今回は親機の設定がないので戻さない。
    const fs::path backup_dir = data_dir_ / kUpdatesDirName / kSettingsBackupDirName;
    fs::create_directories(backup_dir);
    write_text(backup_dir / persistence::kHostSettingsFileName, "host-stale");
    write_text(client_file(), "client-old");
    FileSettingsBackup backup{data_dir_};
    ASSERT_TRUE(backup.backup());

    EXPECT_TRUE(backup.restore());

    EXPECT_FALSE(fs::exists(host_file()));
    EXPECT_FALSE(fs::exists(backup_dir / persistence::kHostSettingsFileName));
    EXPECT_EQ(read_text(client_file()), "client-old");
}

TEST_F(FileSettingsBackupTest, ReportsFailureWhenBackupCopyIsMissingButRestoresTheOther) {
    write_text(host_file(), "host-old");
    write_text(client_file(), "client-old");
    FileSettingsBackup backup{data_dir_};
    ASSERT_TRUE(backup.backup());

    write_text(client_file(), "client-new");
    fs::remove(data_dir_ / kUpdatesDirName / kSettingsBackupDirName /
               persistence::kHostSettingsFileName);
    EXPECT_FALSE(backup.restore());

    EXPECT_EQ(read_text(client_file()), "client-old");
}

}  // namespace
}  // namespace vocroz::updater::win
