// SPDX-License-Identifier: AGPL-3.0-only
//
// インストール先の実行ファイルから起動したプロセス（remote-pa、pa-engine、pa-video
// など）を終了させる。
// 利用者がセッションの終了を承認した後に、ファイルを削除できるようにするために使う。
#pragma once

#include <cstddef>
#include <filesystem>

namespace vocroz::updater::win {

/// folder の下の実行ファイルから起動したプロセスを強制終了し、終わるまで待つ。
/// 同じ名前の別の場所の実行ファイル（開発中のビルドなど）は終了させない。
/// @param folder インストール先（%LOCALAPPDATA%\Programs\VOCROZ\）
/// @return 終了を確かめられなかったプロセスの数。アンインストールを実行するスレッドから呼ぶ。
[[nodiscard]] std::size_t stop_processes_under(const std::filesystem::path& folder);

}  // namespace vocroz::updater::win
