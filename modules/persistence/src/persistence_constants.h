// SPDX-License-Identifier: AGPL-3.0-only
//
// persistence の中だけで使う定数。ファイル名と大きさの上限を 1 か所にまとめる。
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace vocroz::persistence {

/// 親機の設定ファイルの名前。親機モードと子機モードは同じ --data-dir で同時に動けるため
/// （docs/adr/0007-launch-interface.md の単一インスタンスの範囲）、2 つのプロセスが同じファイルを
/// 書き合わないよう、モードごとにファイルを分ける。
inline constexpr std::string_view kHostSettingsFileName = "host-settings.json";

/// 子機の設定ファイルの名前。
inline constexpr std::string_view kClientSettingsFileName = "client-settings.json";

/// プラグインのスキャンの記録のファイルの名前。親機だけが使う。設定とは保存の頻度と壊れたときの
/// 扱いが違うので、別のファイルにする（docs/adr/0032-plugin-catalog-and-loader.md）。
inline constexpr std::string_view kPluginCatalogFileName = "plugin-catalog.json";

/// スキャンの記録のファイルの形式のバージョン。
inline constexpr std::int64_t kPluginCatalogSchemaVersion = 1;

/// 挿入のプラグインの状態のファイルの名前。親機だけが使う。状態は設定の数百倍の大きさになることが
/// あるので、設定のファイルとは分け、設定を保存するたびに書き直さないようにする
/// （docs/adr/0042-plugin-insert.md）。
inline constexpr std::string_view kPluginStatesFileName = "plugin-states.json";

/// プラグインの状態のファイルの形式のバージョン。
inline constexpr std::int64_t kPluginStatesSchemaVersion = 1;

/// 秘密情報を置くサブフォルダの名前（--data-dir の下）。
inline constexpr std::string_view kSecretsDirectoryName = "secrets";

/// ログを置くサブフォルダの名前（--data-dir の下）。
inline constexpr std::string_view kLogsDirectoryName = "logs";

/// クラッシュダンプを置くサブフォルダの名前（--data-dir の下。docs/adr/0008-runtime-behavior.md）。
inline constexpr std::string_view kCrashDirectoryName = "crash";

/// クラッシュダンプのファイル名の拡張子。
inline constexpr std::string_view kCrashDumpExtension = ".dmp";

/// 古いクラッシュダンプを消して残す数。起動時に 1 つ空けておき、次のクラッシュで 5 件になる
/// （docs/adr/0008-runtime-behavior.md の「最新の 5 件だけを残す」）。件数はプロセスごとに数える。
inline constexpr std::size_t kCrashDumpsKeptAtStartup = 4;

/// 書き込み途中の一時ファイルに付ける拡張子。
inline constexpr std::string_view kTemporarySuffix = ".tmp";

/// 1 世代前のバックアップに付ける拡張子。
inline constexpr std::string_view kBackupSuffix = ".bak";

/// 設定ファイルの形式のバージョン。形式を変えたら上げ、古い形式の読み替えをデコーダーに足す。
inline constexpr std::int64_t kSettingsSchemaVersion = 1;

/// 読み込む設定ファイルと秘密情報のファイルの大きさの上限（バイト）。実際の大きさは数百バイトなので、
/// 壊れて巨大になったファイルや別のファイルを丸ごとメモリに読まないための上限として 1 MiB にする。
inline constexpr std::uintmax_t kMaxSmallFileBytes = std::uintmax_t{1024} * 1024;

/// 読み込むプラグインの状態のファイルの大きさの上限（バイト）。保存する挿入は多くても 32 で、
/// 状態 1 つは session::kMaxPluginStateBytes（1 MiB）までなので、Base64 にして（4/3 倍）
/// JSON の識別子を足しても収まる 48 MiB にする。壊れて巨大になったファイルを丸ごと読まないため。
inline constexpr std::uintmax_t kMaxPluginStatesFileBytes = std::uintmax_t{48} * 1024 * 1024;

/// 診断レポートに入れるログの合計の上限（バイト）。メールの添付の上限（多くは 10MB 前後）に
/// 収まるよう、新しいログから 8 MiB までを入れる。
inline constexpr std::uintmax_t kMaxReportLogBytes = std::uintmax_t{8} * 1024 * 1024;

}  // namespace vocroz::persistence
