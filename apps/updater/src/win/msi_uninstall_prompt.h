// SPDX-License-Identifier: AGPL-3.0-only
//
// UninstallPrompt の実装。MSI のメッセージ（INSTALLMESSAGE_USER）として送り、
// Burn の下では WixStdBA にインストーラーの窓のモーダルのメッセージボックスで出させる。
#pragma once

#include <string>

#include "vocroz/update/ports/uninstall_prompt.h"

#include "win/msi_session.h"

namespace vocroz::updater::win {

class MsiUninstallPrompt final : public update::ports::UninstallPrompt {
public:
    /// @param session 実行中のインストール。ライフタイムは呼び出し側が保証する
    /// @param message 確認の本文（MSI の言語に合わせて .wxl で訳したもの）
    MsiUninstallPrompt(const MsiSession& session, std::wstring message);

    [[nodiscard]] bool confirm_ending_session() override;

private:
    const MsiSession& session_;
    std::wstring message_;
};

}  // namespace vocroz::updater::win
