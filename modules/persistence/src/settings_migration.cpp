// SPDX-License-Identifier: AGPL-3.0-only
//
// 設定ファイルの形式のバージョンの移行の実装。

#include "settings_migration.h"

#include <cstddef>
#include <utility>

namespace vocroz::persistence {
namespace {

using nlohmann::json;

constexpr const char* kSchemaVersionKey = "schema_version";

std::optional<std::int64_t> schema_version_of(const json& root) {
    if (!root.is_object()) {
        return std::nullopt;
    }
    const auto version = root.find(kSchemaVersionKey);
    if (version == root.end() || !version->is_number_integer()) {
        return std::nullopt;
    }
    return version->get<std::int64_t>();
}

}  // namespace

std::optional<std::int64_t> read_schema_version(std::string_view text) {
    return schema_version_of(json::parse(text, nullptr, /*allow_exceptions=*/false));
}

common::Result<json, MigrationError> migrate_settings(
    json root, std::span<const SettingsMigration> migrations) {
    const auto version = schema_version_of(root);
    // バージョンは 1 から始まる。0 以下は書いた版がない値なので、壊れたファイルとして扱う。
    if (!version || *version < 1) {
        return common::make_unexpected(MigrationError::kCorrupted);
    }
    const auto current = 1 + static_cast<std::int64_t>(migrations.size());
    if (*version > current) {
        return common::make_unexpected(MigrationError::kNewerVersion);
    }
    for (auto from = *version; from < current; ++from) {
        auto migrated = migrations[static_cast<std::size_t>(from - 1)](std::move(root));
        if (!migrated || !migrated->is_object()) {
            return common::make_unexpected(MigrationError::kCorrupted);
        }
        root = std::move(*migrated);
        root[kSchemaVersionKey] = from + 1;
    }
    return root;
}

}  // namespace vocroz::persistence
