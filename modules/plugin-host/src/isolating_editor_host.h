// SPDX-License-Identifier: AGPL-3.0-only
//
// エディターの依頼を、インスタンスの実行モードで振り分ける PluginEditorHost
// （docs/adr/0063-plugin-out-of-process.md）。別プロセスのホストに読み込んだインスタンスのエディターは
// そのホストの中で開き、このプロセスに読み込んだインスタンスは、このプロセスのエディターのホストに渡す。
#pragma once

#include <memory>

#include "vocroz/session/ports/plugin_editor_host.h"

namespace vocroz::plugin_host {

/// 実行モードで振り分けるエディターのホスト。
/// スレッド安全性: すべて JUCE のメッセージスレッドから呼ぶ。
class IsolatingEditorHost final : public session::PluginEditorHost {
public:
    /// @param in_process このプロセスに読み込んだインスタンスのエディターのホスト。null なら、
    ///                   そのインスタンスには kNotSupported を返す
    explicit IsolatingEditorHost(std::unique_ptr<session::PluginEditorHost> in_process);

    [[nodiscard]] common::Result<void, session::PluginEditorError> open(
        session::PluginInstance& instance, std::string_view title) override;
    void close(const session::PluginInstance& instance) override;
    [[nodiscard]] bool is_open(const session::PluginInstance& instance) const override;

    /// このプロセスのエディターをすべて閉じる。ホストの中のエディターは、インスタンスを破棄すると
    /// ホストごと閉じるので、ここでは閉じない。
    void close_all() override;

private:
    std::unique_ptr<session::PluginEditorHost> in_process_;
};

}  // namespace vocroz::plugin_host
