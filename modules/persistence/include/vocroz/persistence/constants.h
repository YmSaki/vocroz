// SPDX-License-Identifier: AGPL-3.0-only
//
// persistence の外からも参照する定数。設定ファイルの名前は pa-updater が更新の前に退避するので、
// 名前の知識をここ 1 か所に置く（docs/adr/0027-persistence.md）。
#pragma once

#include <array>
#include <string_view>

namespace vocroz::persistence {

/// 親機の設定ファイルの名前（--data-dir の下）。親機モードと子機モードは同じ --data-dir で
/// 同時に動けるため（docs/adr/0007-launch-interface.md の単一インスタンスの範囲）、2 つのプロセスが
/// 同じファイルを書き合わないよう、モードごとにファイルを分ける。
inline constexpr std::string_view kHostSettingsFileName = "host-settings.json";

/// 子機の設定ファイルの名前（--data-dir の下）。
inline constexpr std::string_view kClientSettingsFileName = "client-settings.json";

/// 設定ファイルの名前のすべて。更新の前に退避し、ロールバックで戻す対象
/// （docs/adr/0013-installer-and-updater.md）。設定ファイルを増やしたら、ここにも足す。
inline constexpr std::array<std::string_view, 2> kSettingsFileNames = {kHostSettingsFileName,
                                                                       kClientSettingsFileName};

}  // namespace vocroz::persistence
