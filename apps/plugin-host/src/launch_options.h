// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-plugin-host の起動オプションの定義とパース。引数は内部用で、pa-engine だけが渡す
// （docs/adr/0063-plugin-out-of-process.md）。
#pragma once

#include <string>
#include <variant>

#include "vocroz/common/cli.h"

namespace vocroz::plugin_host_app {

/// 実行するコマンド。
enum class Command {
    kVersion,  ///< バージョンを表示して終了する
    kServe,  ///< 標準入力の依頼を受けて、プラグインを 1 つ読み込んで処理する
};

/// 検証済みの起動オプション。
struct LaunchOptions {
    Command command = Command::kVersion;
};

/// 引数の誤り。
struct LaunchError {
    /// 開発者向けの説明。
    std::string message;
};

/// 引数をパースする。「--version」か「--serve」のどちらか 1 つだけを受け付ける。
/// 利用者がダブルクリックで起動したときに、標準入力を待って止まったままにならないよう、
/// 引数のない起動は誤りにする。
/// @param args プログラム名を除いた引数
/// @return 検証済みのオプションか、誤りの説明。純粋関数。
[[nodiscard]] std::variant<LaunchOptions, LaunchError> parse_launch_options(common::Args args);

}  // namespace vocroz::plugin_host_app
