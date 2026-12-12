// SPDX-License-Identifier: AGPL-3.0-only
//
// アンインストールを進めてよいかの判断。セッションの稼働中だけ利用者に終了を確かめ、
// 確かめられないときは削除しない（本番中の音を止めないことを優先する）。
#pragma once

#include "vocroz/update/ports/session_monitor.h"
#include "vocroz/update/ports/uninstall_prompt.h"

namespace vocroz::update {

/// アンインストールの判断の結果。
enum class UninstallVerdict {
    /// セッションは稼働していない。確認を出さずに続ける。
    kProceed,
    /// 利用者がセッションの終了を承認した。VOCROZ のプロセスを終了してから続ける。
    kEndSessionAndProceed,
    /// 利用者が取り消した。何も削除しない。
    kCancelledByUser,
    /// 表示なしのアンインストールで、確認を出せない。稼働中なので何も削除しない。
    kBlockedWithoutPrompt,
};

/// セッションの稼働中のアンインストールを止めるか、利用者に確かめる。
/// 確認を出すのはセッションの稼働中だけにする（それ以外でモーダルを出さない）。
class UninstallGuard {
public:
    /// @param session_monitor セッションの稼働の判定。判定できないときは稼働中を返す実装を渡す
    /// @param prompt 利用者への確認。ライフタイムは呼び出し側が保証する
    UninstallGuard(ports::SessionMonitor& session_monitor, ports::UninstallPrompt& prompt);

    /// アンインストールを進めてよいかを判断する。
    /// @param can_prompt モーダルの確認を出せる表示（全画面の UI）でアンインストールしているか
    /// @return 判断の結果。kProceed と kEndSessionAndProceed のときだけ削除を続ける。
    /// アンインストールを実行するスレッドから呼ぶ。
    [[nodiscard]] UninstallVerdict check(bool can_prompt);

private:
    ports::SessionMonitor& session_monitor_;
    ports::UninstallPrompt& prompt_;
};

}  // namespace vocroz::update
