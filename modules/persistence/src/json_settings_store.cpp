// SPDX-License-Identifier: AGPL-3.0-only
//
// JsonSettingsStore の実装。親機と子機で読み込みと保存の手順は同じなので、
// 変換の関数を引数にとるテンプレートで 1 か所にまとめる。

#include "json_settings_store.h"

#include <cstdint>
#include <filesystem>
#include <string>

#include "persistence_constants.h"
#include "plugin_state_codec.h"
#include "settings_codec.h"
#include "settings_migration.h"

namespace vocroz::persistence {
namespace {

using session::SettingsError;

// 内容が、この版が読めるより新しい形式のバージョンのファイルかどうか。
bool is_newer_version(const std::string& text, std::int64_t supported_version) {
    const auto version = read_schema_version(text);
    return version && *version > supported_version;
}

std::filesystem::path newer_version_path(const AtomicFile& file) {
    auto path = file.path();
    path += kNewerVersionSuffix;
    return path;
}

// 本体 → バックアップの順に読み、最初にパースできたものを返す。
// バックアップから読めたら、本体が壊れていたことを記録する。設定にはミュートの状態を保存しないので
// （vocroz/session/settings.h）、バックアップから戻しても起動はミュートから始まり、いきなり音は出ない。
// 新しい版が書いたファイル（ロールバックした後）も、壊れたファイルと同じく読めないものとして扱う。
template <typename Settings, typename Decode>
common::Result<Settings, SettingsError> load_settings(const AtomicFile& file, Decode decode,
                                                      std::int64_t supported_version,
                                                      common::Logger& logger) {
    const auto current = file.read_current();
    if (current && current.value()) {
        if (auto settings = decode(*current.value())) {
            return std::move(*settings);
        }
        if (is_newer_version(*current.value(), supported_version)) {
            logger.log(common::LogLevel::kWarning,
                       "設定ファイルはこの版より新しい版が書いたもので、読めません");
        }
    }
    const auto backup = file.read_backup();
    if (backup && backup.value()) {
        if (auto settings = decode(*backup.value())) {
            logger.log(common::LogLevel::kWarning,
                       "設定ファイルを読めなかったため、1 世代前のバックアップから復元しました");
            return std::move(*settings);
        }
    }
    const bool current_missing = current && !current.value();
    const bool backup_missing = backup && !backup.value();
    if (current_missing && backup_missing) {
        return common::make_unexpected(SettingsError::kNotFound);
    }
    const bool read_failed = (!current && current.error() == AtomicFileError::kIoError) ||
                             (!backup && backup.error() == AtomicFileError::kIoError);
    logger.log(common::LogLevel::kError,
               "設定ファイルとバックアップのどちらも読めないため、既定値を使います");
    return common::make_unexpected(read_failed ? SettingsError::kIoError
                                               : SettingsError::kCorrupted);
}

// 今の本体がパースできるときだけバックアップに回し、壊れた内容で正常なバックアップを上書きしない。
// 今の本体が新しい版の書いたものなら、壊れたファイルと同じくバックアップには回さず、上書きする前に
// <本体>.newer へ退避する。ロールバックした旧版の保存で、新しい版の設定を消さないため。
// 退避できなければ保存をやめ、新しい版のファイルを残す。
template <typename Decode>
common::Result<void, SettingsError> save_settings(AtomicFile& file, const std::string& encoded,
                                                  Decode decode, std::int64_t supported_version,
                                                  common::Logger& logger) {
    const auto current = file.read_current();
    const bool current_is_valid =
        current && current.value() && decode(*current.value()).has_value();
    if (current && current.value() && !current_is_valid &&
        is_newer_version(*current.value(), supported_version)) {
        AtomicFile newer{newer_version_path(file)};
        if (!newer.commit(*current.value(), /*keep_current_as_backup=*/false)) {
            logger.log(common::LogLevel::kError,
                       "新しい版の設定ファイルを退避できないため、保存をやめました");
            return common::make_unexpected(SettingsError::kIoError);
        }
        logger.log(common::LogLevel::kWarning,
                   "新しい版の設定ファイルを .newer に退避してから保存しました");
    }
    if (!file.commit(encoded, current_is_valid)) {
        logger.log(common::LogLevel::kError, "設定ファイルを保存できませんでした");
        return common::make_unexpected(SettingsError::kIoError);
    }
    return {};
}

}  // namespace

JsonSettingsStore::JsonSettingsStore(const std::filesystem::path& data_dir, common::Logger& logger)
    : host_file_(data_dir / kHostSettingsFileName),
      plugin_states_file_(data_dir / kPluginStatesFileName, kMaxPluginStatesFileBytes),
      client_file_(data_dir / kClientSettingsFileName),
      logger_(logger) {}

common::Result<session::HostSettings, SettingsError> JsonSettingsStore::load_host() {
    return load_settings<session::HostSettings>(host_file_, decode_host_settings,
                                                kSettingsSchemaVersion, logger_);
}

common::Result<void, SettingsError> JsonSettingsStore::save_host(
    const session::HostSettings& settings) {
    return save_settings(host_file_, encode_host_settings(settings), decode_host_settings,
                         kSettingsSchemaVersion, logger_);
}

common::Result<std::vector<session::SavedPluginState>, SettingsError>
JsonSettingsStore::load_plugin_states() {
    return load_settings<std::vector<session::SavedPluginState>>(
        plugin_states_file_, decode_plugin_states, kPluginStatesSchemaVersion, logger_);
}

common::Result<void, SettingsError> JsonSettingsStore::save_plugin_states(
    std::span<const session::SavedPluginState> states) {
    return save_settings(plugin_states_file_, encode_plugin_states(states), decode_plugin_states,
                         kPluginStatesSchemaVersion, logger_);
}

common::Result<session::ClientSettings, SettingsError> JsonSettingsStore::load_client() {
    return load_settings<session::ClientSettings>(client_file_, decode_client_settings,
                                                  kSettingsSchemaVersion, logger_);
}

common::Result<void, SettingsError> JsonSettingsStore::save_client(
    const session::ClientSettings& settings) {
    return save_settings(client_file_, encode_client_settings(settings), decode_client_settings,
                         kSettingsSchemaVersion, logger_);
}

}  // namespace vocroz::persistence
