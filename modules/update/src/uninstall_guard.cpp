// SPDX-License-Identifier: AGPL-3.0-only
//
// uninstall_guard.h の実装。

#include "vocroz/update/uninstall_guard.h"

namespace vocroz::update {

UninstallGuard::UninstallGuard(ports::SessionMonitor& session_monitor,
                               ports::UninstallPrompt& prompt)
    : session_monitor_(session_monitor), prompt_(prompt) {}

UninstallVerdict UninstallGuard::check(bool can_prompt) {
    if (!session_monitor_.is_session_active()) {
        return UninstallVerdict::kProceed;
    }
    // 表示なしのアンインストールは、利用者の目の前で行われているとは限らない。
    // 本番中の音を黙って止めるより、削除しない側に倒す。
    if (!can_prompt) {
        return UninstallVerdict::kBlockedWithoutPrompt;
    }
    return prompt_.confirm_ending_session() ? UninstallVerdict::kEndSessionAndProceed
                                            : UninstallVerdict::kCancelledByUser;
}

}  // namespace vocroz::update
