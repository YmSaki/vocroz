// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-updater だけで使う定数。終了コードの定義は vocroz/update/updater_exit_code.h にある
// （remote-pa が結果を判断する契約。docs/adr/0013-installer-and-updater.md）。
#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <string_view>

#include "vocroz/update/updater_exit_code.h"

namespace vocroz::updater {

// 終了コードは remote-pa と共有する契約なので、update の公開ヘッダーの定義を引く。
inline constexpr int kExitOk = update::kUpdaterExitOk;
inline constexpr int kExitFatal = update::kUpdaterExitFatal;
inline constexpr int kExitUsage = update::kUpdaterExitUsage;
inline constexpr int kExitUpdateStaged = update::kUpdaterExitUpdateStaged;
inline constexpr int kExitBlockedBySession = update::kUpdaterExitBlockedBySession;
inline constexpr int kExitRejected = update::kUpdaterExitRejected;
inline constexpr int kExitRolledBack = update::kUpdaterExitRolledBack;

/// 起動確認で --version
/// を確かめる実行ファイル（拡張子なし）。バージョン別フォルダに入るものすべて。
inline constexpr std::array<std::string_view, 3> kVersionedExecutables = {"remote-pa", "pa-engine",
                                                                          "pa-updater"};

/// 起動確認で 1 つの実行ファイルを待つ上限。--version は初期化をほとんどしないので
/// 通常は 1 秒もかからない。ウイルス対策ソフトの初回スキャンで遅れる分を見込んだ値。
inline constexpr std::chrono::milliseconds kHealthCheckTimeout{15000};

/// インストール先の起動スタブのファイル名。
inline constexpr std::string_view kLauncherFileName = "vocroz.exe";

/// データフォルダ内の、更新のステージング領域のフォルダ名。
inline constexpr std::string_view kUpdatesDirName = "updates";
/// ステージング領域のパッケージのファイル名。
inline constexpr std::string_view kStagedPackageFileName = "package.zip";
/// ステージング領域の、検証済みマニフェストのファイル名。
inline constexpr std::string_view kStagedManifestFileName = "manifest.txt";
/// ステージング領域の、退避した設定を置くフォルダ名。設定ファイルは元の名前のまま置く。
/// 設定ファイルの名前は persistence の公開ヘッダー（vocroz/persistence/constants.h）から取る。
inline constexpr std::string_view kSettingsBackupDirName = "settings-backup";

/// マニフェストの大きさの上限。9 行の短いテキストなので 16 KiB で十分に余裕がある。
inline constexpr std::uint64_t kMaxManifestSize = 16 * 1024;

}  // namespace vocroz::updater
