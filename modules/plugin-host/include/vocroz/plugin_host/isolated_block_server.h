// SPDX-License-Identifier: AGPL-3.0-only
//
// プラグインのホスト（pa-plugin-host）の側で、共有メモリに届いたブロックをプラグインで処理して
// 返す（docs/adr/0063-plugin-out-of-process.md）。pa-engine の IsolatedPluginProcessor と対になる。
//
// 依頼の中身は別のプロセスが書いたものなので、サンプル数と MIDI の件数を確かめてから使う。
// 範囲の外なら、プラグインを呼ばずに失敗として返す。
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>

#include "vocroz/audio_core/ports/plugin_processor.h"
#include "vocroz/audio_core/realtime.h"
#include "vocroz/plugin_host/isolated_block_channel.h"
#include "vocroz/plugin_host/ports/block_signal.h"

namespace vocroz::plugin_host {

/// 届いたブロックを処理するホストの側。
/// スレッド安全性: ホストの処理のスレッド 1 本だけから使う。
class IsolatedBlockServer {
public:
    /// @param channel 受け渡し口（IsolatedBlockChannel::attach() の結果）
    /// @param plugin  処理するプラグイン。準備済みで、このオブジェクトより長く生きること
    IsolatedBlockServer(IsolatedBlockChannel channel, audio_core::PluginProcessor& plugin) noexcept;

    /// 新しい依頼があれば 1 つ処理して返す。
    /// @return 依頼を処理したら（失敗として返した場合も）true、新しい依頼がなければ false
    /// スレッド安全性:
    /// ホストの処理のスレッドから呼ぶ。プラグインの処理と同じリアルタイムの制約に従う。
    bool serve_pending() noexcept VOCROZ_NONBLOCKING;

    /// stop が true になるまで、合図を待っては依頼を処理する。
    /// @param signal pa-engine からの合図
    /// @param stop   止めるときに true にする
    /// @param poll   合図を待つ時間の上限。合図を取りこぼしても、この間隔で依頼を読み直す
    /// スレッド安全性: ブロックする。ホストの処理のスレッドから呼ぶ。
    void run(BlockSignal& signal, const std::atomic<bool>& stop,
             std::chrono::milliseconds poll) noexcept;

private:
    IsolatedBlockChannel channel_;
    audio_core::PluginProcessor& plugin_;
    audio_core::PluginBusLayout layout_;
    std::array<float*, kIsolatedMaxChannels> channels_{};
    std::uint64_t served_seq_ = 0;
    bool failed_ = false;
};

}  // namespace vocroz::plugin_host
