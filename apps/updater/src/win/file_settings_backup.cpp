// SPDX-License-Identifier: AGPL-3.0-only
//
// file_settings_backup.h の実装。

#include "win/file_settings_backup.h"

#include <cstddef>
#include <system_error>

#include "updater_constants.h"

namespace vocroz::updater::win {

namespace fs = std::filesystem;

FileSettingsBackup::FileSettingsBackup(fs::path data_dir) : data_dir_(std::move(data_dir)) {}

bool FileSettingsBackup::backup() {
    backed_up_.fill(false);
    const fs::path backup_dir = data_dir_ / kUpdatesDirName / kSettingsBackupDirName;
    std::error_code error;
    // 前回の更新の退避が残っていると、今回ないファイルの古い内容と取り違えるので、先に消す。
    fs::remove_all(backup_dir, error);
    if (error) {
        return false;
    }
    for (std::size_t i = 0; i < persistence::kSettingsFileNames.size(); ++i) {
        const fs::path settings = data_dir_ / persistence::kSettingsFileNames[i];
        const bool exists = fs::exists(settings, error);
        if (error) {
            return false;
        }
        if (!exists) {
            // 初回起動前や、親機と子機の片方しか使っていない場合は、退避するものがない。
            continue;
        }
        fs::create_directories(backup_dir, error);
        if (error) {
            return false;
        }
        if (!fs::copy_file(settings, backup_dir / persistence::kSettingsFileNames[i],
                           fs::copy_options::overwrite_existing, error) ||
            error) {
            return false;
        }
        backed_up_[i] = true;
    }
    return true;
}

bool FileSettingsBackup::restore() {
    const fs::path backup_dir = data_dir_ / kUpdatesDirName / kSettingsBackupDirName;
    bool all_restored = true;
    for (std::size_t i = 0; i < persistence::kSettingsFileNames.size(); ++i) {
        if (!backed_up_[i]) {
            continue;
        }
        // 1 つの復元に失敗しても、ほかの設定は戻せるだけ戻す。
        std::error_code error;
        if (!fs::copy_file(backup_dir / persistence::kSettingsFileNames[i],
                           data_dir_ / persistence::kSettingsFileNames[i],
                           fs::copy_options::overwrite_existing, error) ||
            error) {
            all_restored = false;
        }
    }
    return all_restored;
}

}  // namespace vocroz::updater::win
