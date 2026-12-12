// SPDX-License-Identifier: AGPL-3.0-only
//
// 作ったファイルをエクスプローラーで、そのファイルを選んだ状態で開く
// （docs/adr/0061-diagnostic-report-from-ui.md）。
#pragma once

#include <filesystem>

namespace vocroz::pa_desktop::win {

/// explorer.exe を /select 付きで起動し、file を選んだ状態でフォルダを開く。
/// remote-pa のプロセスから起動するので、操作した直後なら新しい窓が前面に出る。
/// @param file 開くファイル（絶対パス）
/// @return explorer.exe を起動できたら true
/// スレッド安全性: どのスレッドからも呼び出し可能（COM を使わない）。
[[nodiscard]] bool reveal_in_explorer(const std::filesystem::path& file);

}  // namespace vocroz::pa_desktop::win
