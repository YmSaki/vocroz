// SPDX-License-Identifier: AGPL-3.0-only
//
// msi_uninstall_prompt.h の実装。

#include "win/msi_uninstall_prompt.h"

#include <utility>

namespace vocroz::updater::win {

MsiUninstallPrompt::MsiUninstallPrompt(const MsiSession& session, std::wstring message)
    : session_(session), message_(std::move(message)) {}

bool MsiUninstallPrompt::confirm_ending_session() {
    // 本文がなければ、何を承認するのか示せないので尋ねない（取り消しとして扱う）。
    if (message_.empty()) {
        return false;
    }
    // 既定のボタンをキャンセル（MB_DEFBUTTON2）にし、Enter の押し間違いで本番中の音を止めない。
    const auto type = static_cast<INSTALLMESSAGE>(INSTALLMESSAGE_USER | MB_OKCANCEL |
                                                  MB_ICONWARNING | MB_DEFBUTTON2);
    // OK 以外（キャンセル、UI が扱わなかった 0、失敗の -1）はすべて取り消しとして扱う。
    return session_.process_message(type, message_) == IDOK;
}

}  // namespace vocroz::updater::win
