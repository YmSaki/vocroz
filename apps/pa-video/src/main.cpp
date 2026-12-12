// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video のエントリポイント。pa-engine が起動して監視する映像の処理のプロセス
// （docs/adr/0046-video-architecture.md）。引数のパース → コンポジションルートの構築 → 実行。
// 落ちても、ハングしても、pa-engine の音声の処理は止まらない（pa-engine が終わらせて起動し直す）。
//   --version              : バージョンを表示して終了
//   --data-dir=<パス>      : pa-engine のデータフォルダ
//   --log-level=<段階>     : error、warn、info、debug
//   --audio-feed=<ハンドル> : 録画と外部出力の音声の共有メモリ（継承したハンドルの値）

#include <iostream>
#include <variant>

#include "vocroz/common/cli.h"
#include "vocroz/common/version_info.h"

#include "launch_options.h"
#include "video_constants.h"

#if defined(_WIN32)
#include "composition_root.h"
#endif

int main(int argc, char** argv) {
    namespace pa_video = vocroz::pa_video;
    const auto parsed = pa_video::parse_launch_options(vocroz::common::make_args(argc, argv));
    if (const auto* error = std::get_if<pa_video::LaunchError>(&parsed)) {
        std::cerr << "pa-video: " << error->message << '\n';
        return pa_video::kExitUsage;
    }
    const auto& options = std::get<pa_video::LaunchOptions>(parsed);
    if (options.command == pa_video::Command::kVersion) {
        std::cout << vocroz::common::version_line("pa-video") << '\n';
        return pa_video::kExitOk;
    }

#if defined(_WIN32)
    pa_video::CompositionRoot root(options);
    return root.run();
#else
    // 名前付きパイプと共有メモリのハンドルの継承は Windows の実装しかないので、ほかの OS
    // では動かない。
    std::cerr << "pa-video: this platform is not supported\n";
    return pa_video::kExitFatal;
#endif
}
