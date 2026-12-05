// SPDX-License-Identifier: AGPL-3.0-only
//
// 設定の形式のバージョンの移行のテスト。製品の移行関数はまだないので、仮の移行関数
// （1 → 2、2 →
// 3）を注入して、順に適用されること、新しすぎるバージョンと移行の失敗を拒むことを確かめる。

#include "settings_migration.h"

#include <array>
#include <optional>
#include <string>

#include <gtest/gtest.h>

#include "settings_codec.h"

namespace vocroz::persistence {
namespace {

using nlohmann::json;

// 仮のバージョン 2: session_name を title に名前を変える。
std::optional<json> rename_session_name(json root) {
    root["title"] = root["session_name"];
    root.erase("session_name");
    return root;
}

// 仮のバージョン 3: 2 の後に適用されたことが分かるよう、title に印を付ける。
std::optional<json> mark_title(json root) {
    if (!root.contains("title") || !root["title"].is_string()) {
        return std::nullopt;
    }
    root["title"] = root["title"].get<std::string>() + "+v3";
    return root;
}

std::optional<json> fail(json) {
    return std::nullopt;
}

constexpr std::array<SettingsMigration, 1> kToV2{rename_session_name};
constexpr std::array<SettingsMigration, 2> kToV3{rename_session_name, mark_title};

json v1() {
    return {{"schema_version", 1}, {"session_name", "合奏"}};
}

TEST(SettingsMigrationTest, ProductionMigrationsMatchTheCurrentVersion) {
    EXPECT_EQ(1 + static_cast<std::int64_t>(kHostSettingsMigrations.size()),
              kSettingsSchemaVersion);
    EXPECT_EQ(1 + static_cast<std::int64_t>(kClientSettingsMigrations.size()),
              kSettingsSchemaVersion);
}

TEST(SettingsMigrationTest, LeavesCurrentVersionUnchanged) {
    const auto migrated = migrate_settings(v1(), std::span<const SettingsMigration>{});
    ASSERT_TRUE(migrated);
    EXPECT_EQ(migrated.value(), v1());
}

TEST(SettingsMigrationTest, MigratesVersion1ToVersion2) {
    const auto migrated = migrate_settings(v1(), kToV2);
    ASSERT_TRUE(migrated);
    EXPECT_EQ(migrated.value(), (json{{"schema_version", 2}, {"title", "合奏"}}));
}

TEST(SettingsMigrationTest, AppliesMigrationsInOrderUpToTheLatestVersion) {
    const auto from_v1 = migrate_settings(v1(), kToV3);
    ASSERT_TRUE(from_v1);
    EXPECT_EQ(from_v1.value(), (json{{"schema_version", 3}, {"title", "合奏+v3"}}));

    // 途中のバージョンのファイルは、そこから先の移行関数だけを適用する。
    const auto from_v2 = migrate_settings(json{{"schema_version", 2}, {"title", "a"}}, kToV3);
    ASSERT_TRUE(from_v2);
    EXPECT_EQ(from_v2.value(), (json{{"schema_version", 3}, {"title", "a+v3"}}));
}

TEST(SettingsMigrationTest, RejectsNewerVersionAsNewer) {
    const auto migrated = migrate_settings(json{{"schema_version", 3}}, kToV2);
    ASSERT_FALSE(migrated);
    EXPECT_EQ(migrated.error(), MigrationError::kNewerVersion);
}

TEST(SettingsMigrationTest, RejectsMalformedVersionAsCorrupted) {
    for (const auto& root : {json::array(), json{{"a", 1}}, json{{"schema_version", "1"}},
                             json{{"schema_version", 1.5}}, json{{"schema_version", 0}},
                             json{{"schema_version", -1}}}) {
        const auto migrated = migrate_settings(root, kToV2);
        ASSERT_FALSE(migrated) << root.dump();
        EXPECT_EQ(migrated.error(), MigrationError::kCorrupted) << root.dump();
    }
}

TEST(SettingsMigrationTest, FailedMigrationIsCorrupted) {
    constexpr std::array<SettingsMigration, 1> kFailing{fail};
    const auto migrated = migrate_settings(v1(), kFailing);
    ASSERT_FALSE(migrated);
    EXPECT_EQ(migrated.error(), MigrationError::kCorrupted);
}

TEST(SettingsMigrationTest, ReadsSchemaVersion) {
    EXPECT_EQ(read_schema_version(R"({"schema_version":7})"), 7);
    EXPECT_EQ(read_schema_version("not json"), std::nullopt);
    EXPECT_EQ(read_schema_version(R"({"schema_version":"7"})"), std::nullopt);
    EXPECT_EQ(read_schema_version("[]"), std::nullopt);
}

// --- デコーダーとの組み合わせ ---

// 仮のバージョン 2: マスターのフェーダーを 6 dB 下げる（移行が適用されたことが値で分かる）。
std::optional<json> lower_master(json root) {
    root["master_gain_db"] = root["master_gain_db"].get<double>() - 6.0;
    return root;
}

// 仮のバージョン 2: 子機の表示名に印を付ける。
std::optional<json> mark_display_name(json root) {
    root["display_name"] = root["display_name"].get<std::string>() + "!";
    return root;
}

TEST(SettingsMigrationTest, HostDecoderReadsVersion1FileThroughMigration) {
    constexpr std::array<SettingsMigration, 1> kHostToV2{lower_master};
    session::HostSettings settings;
    settings.session_name = "合奏";
    settings.master_gain_db = -3.0;
    const auto decoded = decode_host_settings_with(encode_host_settings(settings), kHostToV2);
    ASSERT_TRUE(decoded);
    settings.master_gain_db = -9.0;
    EXPECT_EQ(*decoded, settings);
}

TEST(SettingsMigrationTest, ClientDecoderReadsVersion1FileThroughMigration) {
    constexpr std::array<SettingsMigration, 1> kClientToV2{mark_display_name};
    session::ClientSettings settings;
    settings.display_name = "Vo";
    const auto decoded = decode_client_settings_with(encode_client_settings(settings), kClientToV2);
    ASSERT_TRUE(decoded);
    settings.display_name = "Vo!";
    EXPECT_EQ(*decoded, settings);
}

TEST(SettingsMigrationTest, DecodersRejectNewerVersion) {
    const auto host = encode_host_settings(session::HostSettings{});
    auto newer = json::parse(host);
    newer["schema_version"] = kSettingsSchemaVersion + 1;
    EXPECT_FALSE(decode_host_settings(newer.dump()));
    // 移行関数の列が長ければ、同じファイルも現行のバージョンとして読める。
    constexpr std::array<SettingsMigration, 1> kHostToV2{lower_master};
    EXPECT_TRUE(decode_host_settings_with(newer.dump(), kHostToV2));
}

}  // namespace
}  // namespace vocroz::persistence
