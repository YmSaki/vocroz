// SPDX-License-Identifier: AGPL-3.0-only
//
// プラグインノードの失敗の印。オーディオスレッドが立て、コントロールスレッドが読む。
// グラフを差し替えても同じ印を引き継ぐので、失敗したプラグインはプラグインを読み込み直すまで
// 無音のままになり、失敗したことをオペレーターに知らせられる
// （docs/adr/0041-plugin-editor-and-failure-notice.md）。
#pragma once

#include <atomic>

#include "vocroz/audio_core/ports/plugin_processor.h"
#include "vocroz/audio_core/realtime.h"

namespace vocroz::audio_core {

/// プラグインノードの失敗の印。std::shared_ptr で NodeSpec::make_plugin() に渡す。
/// 一度立てたら下ろさない。プラグインを読み込み直すときは、新しい印を作る。
/// 最初に立てたときの理由を持つ。続けて起きた別の失敗（落ちたホストが間に合わないなど）で
/// 理由を上書きしないため（docs/adr/0063-plugin-out-of-process.md）。
/// スレッド安全性: raise() はオーディオスレッドから、raised() と reason() はどのスレッドからも
/// 呼び出し可能。
class PluginFault {
public:
    /// 失敗の印を立てる。立っていれば何もしない（最初の理由を残す）。
    /// @param reason 失敗の区分。kOk を渡したら kFailed として扱う
    /// スレッド安全性: オーディオスレッドから呼び出し可能。ブロックせず、ヒープを確保しない。
    void raise(PluginProcessStatus reason = PluginProcessStatus::kFailed) noexcept
        VOCROZ_NONBLOCKING;

    /// @return 印が立っていれば true
    /// スレッド安全性: どのスレッドからも呼び出し可能。オーディオスレッドからも呼べる。
    [[nodiscard]] bool raised() const noexcept VOCROZ_NONBLOCKING;

    /// @return 最初に立てたときの理由。立っていなければ kOk
    /// スレッド安全性: どのスレッドからも呼び出し可能。オーディオスレッドからも呼べる。
    [[nodiscard]] PluginProcessStatus reason() const noexcept VOCROZ_NONBLOCKING;

private:
    // 立っていなければ kOk。std::atomic の列挙型はロックフリーで、オーディオスレッドで使える。
    std::atomic<PluginProcessStatus> reason_{PluginProcessStatus::kOk};
};

}  // namespace vocroz::audio_core
