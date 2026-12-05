// SPDX-License-Identifier: AGPL-3.0-only
//
// 設定ファイルの形式のバージョンの移行。バージョン N の JSON を N+1 の JSON に書き換える移行関数を
// 順に並べ、読み込んだファイルを現行のバージョンまで 1 段ずつ移行する。
// 移行関数は JSON から JSON への純粋関数にし、型と必須のフィールドの検証は移行の後でデコーダーが
// 現行の形式に対してだけ行う（古い形式ごとの検証を持たずに済ませるため）。
// 決めたことは docs/adr/0027-persistence.md の「形式のバージョンの移行」にある。
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include <nlohmann/json.hpp>

#include "vocroz/common/result.h"

#include "persistence_constants.h"

namespace vocroz::persistence {

/// バージョン N の設定の JSON（オブジェクト）を、バージョン N+1 の JSON にする移行関数。
/// schema_version は migrate_settings() が書き換えるので、移行関数は触らなくてよい。
/// 状態を持たない純粋関数にする（同じ入力から常に同じ結果を返す）。
/// @return 移行した JSON。移行できない内容なら std::nullopt（壊れたファイルとして扱われる）
using SettingsMigration = std::optional<nlohmann::json> (*)(nlohmann::json root);

/// 親機の設定の移行関数の列。要素 i はバージョン i+1 を i+2 にする。
/// 親機と子機は同じ kSettingsSchemaVersion を使うので、片方だけ形式を変えるときも
/// もう片方には何もしない移行関数を足し、列の長さをそろえる。
inline constexpr std::array<SettingsMigration, 0> kHostSettingsMigrations{};

/// 子機の設定の移行関数の列。要素 i はバージョン i+1 を i+2 にする。
inline constexpr std::array<SettingsMigration, 0> kClientSettingsMigrations{};

static_assert(kSettingsSchemaVersion ==
                  1 + static_cast<std::int64_t>(kHostSettingsMigrations.size()),
              "形式のバージョンを上げたら、親機の設定の移行関数を足す");
static_assert(kSettingsSchemaVersion ==
                  1 + static_cast<std::int64_t>(kClientSettingsMigrations.size()),
              "形式のバージョンを上げたら、子機の設定の移行関数を足す");

/// migrate_settings() の失敗。
enum class MigrationError {
    kCorrupted,  ///< オブジェクトでない、バージョンがない、1 より小さい、移行関数が失敗した
    kNewerVersion,  ///< 現行より新しいバージョン（ロールバックした旧版が新しい版の設定を読んだ）
};

/// 設定の JSON の schema_version を読む。
/// @param text ファイルの内容
/// @return バージョン。JSON のオブジェクトでないか、整数の schema_version がなければ std::nullopt
[[nodiscard]] std::optional<std::int64_t> read_schema_version(std::string_view text);

/// 設定の JSON を、移行関数の列の最後のバージョン（1 + migrations.size()）まで順に移行する。
/// @param root       パースした設定の JSON
/// @param migrations 移行関数の列。要素 i はバージョン i+1 を i+2 にする
/// @return 現行のバージョンの JSON（schema_version も現行の値にしたもの）。現行のバージョンなら
///         そのまま返す。失敗したら理由
/// スレッド安全性: 状態を持たないので、どのスレッドからでも呼べる。
[[nodiscard]] common::Result<nlohmann::json, MigrationError> migrate_settings(
    nlohmann::json root, std::span<const SettingsMigration> migrations);

}  // namespace vocroz::persistence
