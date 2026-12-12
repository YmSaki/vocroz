// SPDX-License-Identifier: AGPL-3.0-only
//
// vocroz-uninstall-actions.dll: MSI のカスタムアクションの入口と組み立て。
// アンインストールの前に、セッションの稼働中なら利用者に終了を確かめる
// （docs/adr/0013-installer-and-updater.md）。判断は vocroz::update::UninstallGuard にあり、
// ここはプロパティの読み取り、アダプターの組み立て、判断の結果の MSI の戻り値への変換だけを持つ。

// clang-format off
#include <windows.h>
#include <msiquery.h>
// clang-format on

#include <filesystem>
#include <optional>
#include <string>

#include "vocroz/update/uninstall_guard.h"

#include "win/install_dir_process_stopper.h"
#include "win/known_paths.h"
#include "win/msi_session.h"
#include "win/msi_uninstall_prompt.h"
#include "win/mutex_session_monitor.h"
#include "win/win32_text.h"

namespace vocroz::updater::win {
namespace {

// Burn の表示の段階（BOOTSTRAPPER_DISPLAY）で、モーダルの確認を出せる全画面の UI を表す値。
// バンドルが WixBundleUILevel を VOCROZ_BUNDLE_UI_LEVEL として渡す（installer/Bundle.wxs）。
constexpr std::wstring_view kBundleDisplayFull = L"4";

// MSI の UILevel で UI を出さない（INSTALLUILEVEL_NONE）値。
constexpr std::wstring_view kMsiUiLevelNone = L"2";

// 確認の本文を持つ MSI のプロパティ（installer/Package.wxs。言語ごとの .wxl で訳す）。
constexpr const wchar_t* kPromptProperty = L"VocrozSessionActivePrompt";

// モーダルの確認を出せるか。Burn の下では、MSI 自身の UILevel は常に「UI なし」で、
// 表示はバンドルの WixStdBA が受け持つので、バンドルの表示の段階で判断する。
// バンドルを通さずに msiexec で直接削除したときは、MSI の UILevel で判断する。
[[nodiscard]] bool can_prompt(const MsiSession& session) {
    const std::wstring bundle_display = session.property(L"VOCROZ_BUNDLE_UI_LEVEL");
    if (!bundle_display.empty()) {
        return bundle_display == kBundleDisplayFull;
    }
    const std::wstring ui_level = session.property(L"UILevel");
    return !ui_level.empty() && ui_level != kMsiUiLevelNone;
}

[[nodiscard]] UINT confirm_uninstall(MSIHANDLE install) {
    const MsiSession session{install};
    const std::optional<std::filesystem::path> data_dir = default_data_dir();
    if (!data_dir) {
        // セッションの有無を確かめられないまま削除すると、本番中の音を止めるおそれがある。
        session.log(L"VOCROZ: cannot resolve the data folder; uninstall is stopped");
        return ERROR_INSTALL_FAILURE;
    }
    MutexSessionMonitor session_monitor{narrow(data_dir->wstring())};
    MsiUninstallPrompt prompt{session, session.property(kPromptProperty)};
    update::UninstallGuard guard{session_monitor, prompt};

    switch (guard.check(can_prompt(session))) {
        case update::UninstallVerdict::kProceed:
            return ERROR_SUCCESS;
        case update::UninstallVerdict::kEndSessionAndProceed: {
            // MSI の INSTALLFOLDER はディレクトリのプロパティで、コストの計算の後に確定している。
            const std::filesystem::path install_dir{session.property(L"INSTALLFOLDER")};
            if (install_dir.empty() || stop_processes_under(install_dir) != 0) {
                // 終了できなかったプロセスのファイルは、MSI の使用中のファイルの確認で扱われる。
                session.log(L"VOCROZ: some processes under the install folder are still running");
            }
            session.log(L"VOCROZ: the user ended the active session to uninstall");
            return ERROR_SUCCESS;
        }
        case update::UninstallVerdict::kCancelledByUser:
            session.log(L"VOCROZ: uninstall was cancelled because a session is active");
            return ERROR_INSTALL_USEREXIT;
        case update::UninstallVerdict::kBlockedWithoutPrompt:
            session.log(
                L"VOCROZ: a session is active and the uninstall has no UI to confirm; "
                L"uninstall is stopped");
            return ERROR_INSTALL_FAILURE;
    }
    return ERROR_INSTALL_FAILURE;
}

}  // namespace
}  // namespace vocroz::updater::win

/// アンインストールの前の確認（installer/Package.wxs の VocrozConfirmUninstall）。
/// MSI の即時実行のカスタムアクションとして、InstallValidate より前に 1 回呼ばれる。
/// @param install 実行中のインストールのハンドル
/// @return ERROR_SUCCESS で続ける。ERROR_INSTALL_USEREXIT（利用者の取り消し）と
/// ERROR_INSTALL_FAILURE で、何も削除せずにアンインストールを終える。
extern "C" UINT __stdcall VocrozConfirmUninstall(MSIHANDLE install) {
    // 例外を MSI の呼び出し元へ送出しない。想定外の失敗では、削除しない側に倒す。
    try {
        return vocroz::updater::win::confirm_uninstall(install);
    } catch (...) {
        return ERROR_INSTALL_FAILURE;
    }
}
