// SPDX-License-Identifier: AGPL-3.0-only
//
// 別プロセスのホスト（pa-plugin-host）に読み込んだプラグイン 1 つを、session の PluginInstance
// ポートとして扱う（docs/adr/0063-plugin-out-of-process.md）。処理はグラフに渡す
// IsolatedPluginProcessor、状態の保存と復元とエディターはホストへの依頼で行う。
// 破棄すると、ホストに終わるよう知らせ、終わらなければ強制終了する。
#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

#include "vocroz/plugin_host/isolated_plugin_processor.h"
#include "vocroz/session/ports/plugin_editor_host.h"
#include "vocroz/session/ports/plugin_loader.h"

#include "isolated_host_client.h"

namespace vocroz::plugin_host {

/// 依頼の待ち時間。
struct IsolatedRequestTimeouts {
    std::chrono::milliseconds request;  ///< 状態とエディターの依頼の返事を待つ上限
    std::chrono::milliseconds shutdown;  ///< 破棄のとき、ホストが自分で終わるのを待つ上限
};

/// ホストに読み込んだプラグイン 1 つ。
/// スレッド安全性: すべて JUCE のメッセージスレッドから呼ぶ。破棄もそのスレッドで行う。
class IsolatedPluginInstance final : public session::PluginInstance {
public:
    /// @param client    読み込みを済ませたホストとの経路
    /// @param processor グラフに渡す処理
    /// @param timeouts  依頼の待ち時間
    IsolatedPluginInstance(std::unique_ptr<IsolatedHostClient> client,
                           std::shared_ptr<IsolatedPluginProcessor> processor,
                           IsolatedRequestTimeouts timeouts);
    ~IsolatedPluginInstance() override;
    IsolatedPluginInstance(const IsolatedPluginInstance&) = delete;
    IsolatedPluginInstance& operator=(const IsolatedPluginInstance&) = delete;

    [[nodiscard]] std::shared_ptr<audio_core::PluginProcessor> processor() const override;

    /// ホストに状態を取らせる。ホストが終わっているか、返事がなければ失敗にする。
    [[nodiscard]] common::Result<std::vector<std::uint8_t>, session::PluginStateError> save_state()
        override;

    /// ホストに状態を戻させる。ホストが終わっているか、返事がなければ失敗にする。
    [[nodiscard]] common::Result<void, session::PluginStateError> restore_state(
        std::span<const std::uint8_t> state) override;

    /// ホストの中でエディターのウィンドウを開く。
    /// @param title ウィンドウのタイトル（UTF-8）
    /// @return 開けなかったら kOpenFailed（ホストが終わった、プラグインが失敗した、返事がない）
    [[nodiscard]] common::Result<void, session::PluginEditorError> open_editor(
        std::string_view title);

    /// ホストの中のエディターのウィンドウを閉じる。開いていなければ何もしない。
    /// プラグインの状態には触れないので const にする（PluginEditorHost::close() が const の
    /// インスタンスで呼ぶため）。
    void close_editor() const;

    /// @return ホストの中でエディターのウィンドウが開いていれば true
    [[nodiscard]] bool is_editor_open() const noexcept;

private:
    std::unique_ptr<IsolatedHostClient> client_;
    std::shared_ptr<IsolatedPluginProcessor> processor_;
    IsolatedRequestTimeouts timeouts_;
};

}  // namespace vocroz::plugin_host
