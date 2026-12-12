// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-plugin-host のエントリポイント。引数のパース → コンポジションルートの構築 → 実行。
// pa-engine がアウトオブプロセスで動かすプラグインのインスタンス 1 つにつき 1 つ起動し、
// 標準入出力の制御メッセージと共有メモリでやり取りする（docs/adr/0063-plugin-out-of-process.md）。
// 不良プラグインで落ちても止まっても、巻き込まれるのはこのプロセスだけになる。
//   --version : バージョンを表示して終了
//   --serve   : 標準入力の依頼を受けて、プラグインを 1 つ読み込んで処理する

#include <iostream>
#include <variant>

#include "vocroz/common/cli.h"
#include "vocroz/common/version_info.h"

#include "composition_root.h"
#include "host_app_constants.h"
#include "launch_options.h"

int main(int argc, char** argv) {
    namespace app = vocroz::plugin_host_app;
    const auto parsed = app::parse_launch_options(vocroz::common::make_args(argc, argv));
    if (const auto* error = std::get_if<app::LaunchError>(&parsed)) {
        std::cerr << "pa-plugin-host: " << error->message << '\n';
        return app::kExitUsage;
    }
    if (std::get<app::LaunchOptions>(parsed).command == app::Command::kVersion) {
        std::cout << vocroz::common::version_line("pa-plugin-host") << '\n';
        return app::kExitOk;
    }
    app::CompositionRoot root;
    return root.run();
}
