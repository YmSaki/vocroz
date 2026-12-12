// SPDX-License-Identifier: AGPL-3.0-only
//
// UpdaterLauncher の Win32 の実装。remote-pa と同じフォルダ（バージョン別フォルダ）の
// pa-updater.exe を、remote-pa
// と同じデータフォルダで起動する（docs/adr/0013-installer-and-updater.md）。
// データフォルダをそろえるのは、pa-updater が本番中かどうかを、そのデータフォルダの
// pa-engine のミューテックスで判断するため。
#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "vocroz/common/ports/logger.h"
#include "vocroz/update/ports/updater_launcher.h"

namespace vocroz::pa_desktop::win {

/// CreateProcessW で pa-updater を起動する UpdaterLauncher。
/// スレッド安全性: JUCE のメッセージスレッドから呼ぶ。
class Win32UpdaterLauncher final : public update::ports::UpdaterLauncher {
public:
    /// @param executable pa-updater.exe のパス
    /// @param data_dir データフォルダ（絶対パス）
    /// @param restart_args 再起動のときに起動スタブへ渡す引数（UTF-8）
    /// @param logger 起動の失敗の出力先。このオブジェクトより長く生存させる
    Win32UpdaterLauncher(std::filesystem::path executable, const std::filesystem::path& data_dir,
                         const std::vector<std::string>& restart_args, common::Logger& logger);
    /// ハンドルを閉じる。実行中の確認は止めない（ダウンロードを途中で捨てないため）。
    ~Win32UpdaterLauncher() override;

    Win32UpdaterLauncher(const Win32UpdaterLauncher&) = delete;
    Win32UpdaterLauncher& operator=(const Win32UpdaterLauncher&) = delete;

    [[nodiscard]] bool start_check() override;
    [[nodiscard]] std::optional<update::ports::UpdaterExit> poll_check() override;
    [[nodiscard]] bool start_apply() override;

private:
    void read_available_output();
    void close_check() noexcept;

    std::filesystem::path executable_;
    std::wstring check_command_line_;
    std::wstring apply_command_line_;
    common::Logger& logger_;
    // HANDLE。windows.h をヘッダーに出さないため void* で持つ。
    void* check_process_ = nullptr;
    void* check_output_ = nullptr;
    std::string output_;
};

}  // namespace vocroz::pa_desktop::win
