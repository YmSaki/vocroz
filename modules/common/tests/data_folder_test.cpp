// SPDX-License-Identifier: AGPL-3.0-only
//
// data_folder.h のテスト。
// 既定のデータフォルダが %LOCALAPPDATA%\VOCROZ
// であること（docs/adr/0007-launch-interface.md）を固定する。
// 名前が変わると、既存のユーザーの設定とログが見えなくなるため。

#include "vocroz/common/data_folder.h"

#include <gtest/gtest.h>

namespace vocroz::common {
namespace {

TEST(DataFolderTest, FolderNameIsVocroz) {
    EXPECT_EQ(kDataFolderName, "VOCROZ");
}

TEST(DataFolderTest, DefaultDataDirIsVocrozUnderLocalAppData) {
    const std::filesystem::path local_app_data =
        std::filesystem::path{"Users"} / "user" / "AppData" / "Local";
    EXPECT_EQ(default_data_dir_under(local_app_data), local_app_data / "VOCROZ");
}

TEST(DataFolderTest, KeepsNonAsciiLocalAppData) {
    // ユーザー名に日本語を含んでも、その下にフォルダ名を足すだけにする。
    const std::filesystem::path local_app_data =
        std::filesystem::path{u8"ユーザー"} / "AppData" / "Local";
    const std::filesystem::path result = default_data_dir_under(local_app_data);
    EXPECT_EQ(result.parent_path(), local_app_data);
    EXPECT_EQ(result.filename(), std::filesystem::path{"VOCROZ"});
}

}  // namespace
}  // namespace vocroz::common
