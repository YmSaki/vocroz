// SPDX-License-Identifier: AGPL-3.0-only
//
// プラグインを別プロセスのホスト（pa-plugin-host）に読み込む PluginLoader
// （docs/adr/0063-plugin-out-of-process.md）。読み込みごとに、推測されにくい名前の共有メモリと合図を
// 作り、ホストを 1 つ起動して、読み込みと受け渡し口へのつなぎ込みを依頼する。
#pragma once

#include <memory>

#include "vocroz/plugin_host/factories.h"
#include "vocroz/plugin_host/ports/host_process.h"
#include "vocroz/session/ports/plugin_loader.h"
#include "vocroz/session/ports/secure_random.h"

namespace vocroz::plugin_host {

/// 別プロセスのホストに読み込むローダー。
/// スレッド安全性: JUCE のメッセージスレッド 1 本から使う。
class IsolatedPluginLoader final : public session::PluginLoader {
public:
    /// @param launcher ホストの起動
    /// @param random   共有メモリと合図の名前の乱数。このオブジェクトより長く生きること
    /// @param timeouts 待ち時間
    IsolatedPluginLoader(std::unique_ptr<HostLauncher> launcher, session::SecureRandom& random,
                         IsolatedLoaderTimeouts timeouts);

    /// ホストを起動して読み込む。共有メモリ、合図、ホストを用意できない、ホストが返事をせずに
    /// 終わった、時間内に返事がない、のどれも kInstantiateFailed にする。
    [[nodiscard]] common::Result<std::unique_ptr<session::PluginInstance>, session::PluginLoadError>
    load(const session::PluginDescription& description) override;

private:
    std::unique_ptr<HostLauncher> launcher_;
    session::SecureRandom& random_;
    IsolatedLoaderTimeouts timeouts_;
};

}  // namespace vocroz::plugin_host
