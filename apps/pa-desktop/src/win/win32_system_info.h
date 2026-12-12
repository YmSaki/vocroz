// SPDX-License-Identifier: AGPL-3.0-only
//
// 診断レポートに書く OS と PC の説明（docs/adr/0061-diagnostic-report-from-ui.md）。
// コンピューター名、ユーザー名、ハードウェアの識別子は個人や PC の特定につながるので集めない。
#pragma once

#include <string>
#include <vector>

namespace vocroz::pa_desktop::win {

/// OS の版、CPU のアーキテクチャと論理プロセッサーの数、物理メモリの大きさを 1 行ずつ返す。
/// 取れなかった項目は「不明」と書く。
/// @return 説明の行
/// スレッド安全性: どのスレッドからも呼び出し可能。
[[nodiscard]] std::vector<std::string> describe_system();

}  // namespace vocroz::pa_desktop::win
