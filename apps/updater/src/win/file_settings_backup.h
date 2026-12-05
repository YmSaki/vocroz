// SPDX-License-Identifier: AGPL-3.0-only
//
// SettingsBackup の実装。データフォルダの設定ファイル（host-settings.json と
// client-settings.json）を updates/settings-backup に複製し、ロールバックで戻す。
#pragma once

#include <array>
#include <filesystem>

#include "vocroz/persistence/constants.h"
#include "vocroz/update/ports/settings_backup.h"

namespace vocroz::updater::win {

/// 設定ファイルの退避と復元。std::filesystem だけを使う。
/// backup() と restore() は同じ pa-updater の実行の中で、コントロールスレッドから呼ぶ。
class FileSettingsBackup final : public update::ports::SettingsBackup {
public:
    /// @param data_dir データフォルダ
    explicit FileSettingsBackup(std::filesystem::path data_dir);

    /// 存在する設定ファイルだけを退避する。片方だけある、どちらもない場合も成功とする。
    /// @return すべての存在する設定ファイルを退避できたら true
    [[nodiscard]] bool backup() override;

    /// backup() の時点で存在した設定ファイルを、退避した内容に戻す。1 つが失敗しても残りは戻す。
    /// @return すべて戻せたら true
    [[nodiscard]] bool restore() override;

private:
    std::filesystem::path data_dir_;
    /// backup() の時点で、persistence::kSettingsFileNames の各ファイルが存在して退避したか。
    std::array<bool, persistence::kSettingsFileNames.size()> backed_up_{};
};

}  // namespace vocroz::updater::win
