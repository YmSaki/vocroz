// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-plugin-host のコンポジションルート（docs/adr/0063-plugin-out-of-process.md）。
// JUCE のローダーとエディターのホストを IsolatedHostService に注入し、制御メッセージのパイプの
// 読み出しのスレッドと、JUCE のメッセージループ（プラグインを作り、破棄するスレッド）を動かす。
#pragma once

namespace vocroz::plugin_host_app {

/// 依存を組み立て、pa-engine が標準入力を閉じるまでプラグインのホストとして動く。
class CompositionRoot {
public:
    CompositionRoot() = default;

    /// ホストとして動く。
    /// @return 終了コード
    int run();
};

}  // namespace vocroz::plugin_host_app
