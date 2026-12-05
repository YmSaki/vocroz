// SPDX-License-Identifier: AGPL-3.0-only
//
// 既定のデータフォルダ（--data-dir の既定。docs/adr/0007-launch-interface.md）の規則。
// remote-pa、pa-engine、pa-updater が同じ規則で同じフォルダを指さないと、設定、ログ、
// 単一インスタンスの範囲、エンジンとのパイプが食い違うので、規則をここに 1 つだけ置く。
// OS の既知のフォルダ（%LOCALAPPDATA%）の取得は OS に依存するので、各アプリの src/win/ が行う。
#pragma once

#include <filesystem>
#include <string_view>

namespace vocroz::common {

/// 既定のデータフォルダの、ユーザーのローカルのアプリケーションデータ（%LOCALAPPDATA%）の下での名前。
/// インストール先（%LOCALAPPDATA%\Programs\VOCROZ）とは別のフォルダで、アンインストール後も残す。
inline constexpr std::string_view kDataFolderName = "VOCROZ";

/// 既定のデータフォルダ（%LOCALAPPDATA%\VOCROZ）を、ローカルのアプリケーションデータの場所から作る。
/// @param local_app_data ローカルのアプリケーションデータの場所（Windows では
/// FOLDERID_LocalAppData）
/// @return local_app_data の下の kDataFolderName。フォルダは作らない
/// スレッド安全性: どのスレッドから呼んでもよい（状態を持たない）。
[[nodiscard]] std::filesystem::path default_data_dir_under(
    const std::filesystem::path& local_app_data);

}  // namespace vocroz::common
