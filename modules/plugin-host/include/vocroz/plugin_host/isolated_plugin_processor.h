// SPDX-License-Identifier: AGPL-3.0-only
//
// 別プロセスのホスト（pa-plugin-host）で動かすプラグインを、グラフのプラグインノードとして
// 呼ぶ PluginProcessor（pa-engine 側。docs/adr/0063-plugin-out-of-process.md）。
//
// オーディオスレッドはホストを待たない。ブロックごとに、前のブロックで依頼した結果を共有メモリの
// 番号で確かめて受け取り、今のブロックの入力を依頼して合図を送る。そのため出力は入力より
// kIsolationDelaySamples（1 ブロック）遅れ、latency_samples() にこの遅れを足して PDC で補正する。
// ブロックの長さが変わっても遅れが一定になるよう、受け取った出力はこのオブジェクトの中の FIFO に
// 溜めて、kIsolationDelaySamples だけ遅らせて読み出す。
//
// 失敗の扱い（フェイルセーフ）:
// - ホストが間に合わなかったブロックは無音にし、入力の MIDI は次の依頼に持ち越す（Note Off を
//   落とすと音残りになるため）。間に合わないことが続けば kFailed を返し、グラフがノードを無音にして
//   失敗の印（PluginFault）を立てる。
// - ホストの中でプラグインが失敗したとき、ホストのプロセスが落ちたとき（mark_host_lost()）は、
//   すぐに kFailed を返す。
// - 一度失敗したら、読み込み直すまで kFailed を返し続ける。
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "vocroz/audio_core/midi_event.h"
#include "vocroz/audio_core/ports/plugin_processor.h"
#include "vocroz/audio_core/realtime.h"
#include "vocroz/common/result.h"
#include "vocroz/plugin_host/isolated_block_channel.h"
#include "vocroz/plugin_host/ports/block_signal.h"
#include "vocroz/plugin_host/ports/shared_block_memory.h"

namespace vocroz::plugin_host {

/// アウトオブプロセスのプラグインが失敗した理由。
enum class IsolationFault : std::uint8_t {
    kNone,          ///< 失敗していない
    kPluginFailed,  ///< ホストの中でプラグインの処理が失敗した（例外など）
    kHostLost,  ///< ホストのプロセスが終了した（落ちた、強制終了された）
    kDeadlineMissed,  ///< ホストが処理の期限に間に合わないことが続いた（止まった、重すぎる）
};

/// 別プロセスのホストで動かすプラグインの処理。
/// スレッド安全性: process() はオーディオスレッドから、mark_host_lost()、fault()、late_blocks() は
/// どのスレッドからも、layout() と latency_samples() はコントロールスレッドから呼ぶ。
class IsolatedPluginProcessor final : public audio_core::PluginProcessor {
public:
    /// ホストが報告したプラグインの形。
    struct Config {
        /// ホストで読み込んだプラグインの入出力のチャンネル数。
        audio_core::PluginBusLayout layout;
        /// ホストで読み込んだプラグインが報告する処理の遅延（サンプル）。
        std::size_t plugin_latency_samples = 0;
    };

    /// 作った受け渡し口の上に処理を作る。ホストはプラグインを読み込んで受け渡し口につなぎ、
    /// 依頼を待つ状態にしてあること。
    /// @param memory 共有メモリ。IsolatedBlockChannel::create() 済みのもの
    /// @param request_signal ホストへの合図
    /// @param config ホストが報告したプラグインの形
    /// @return 処理。メモリが受け渡し口として読めなければ理由
    /// スレッド安全性: オーディオスレッド外で呼ぶ（バッファを確保する）。
    [[nodiscard]] static common::Result<std::shared_ptr<IsolatedPluginProcessor>,
                                        IsolatedBlockError>
    create(std::unique_ptr<SharedBlockMemory> memory, std::unique_ptr<BlockSignal> request_signal,
           Config config);

    ~IsolatedPluginProcessor() override;
    IsolatedPluginProcessor(const IsolatedPluginProcessor&) = delete;
    IsolatedPluginProcessor& operator=(const IsolatedPluginProcessor&) = delete;

    [[nodiscard]] audio_core::PluginBusLayout layout() const noexcept override;

    /// @return プラグインの遅延に kIsolationDelaySamples を足した値
    [[nodiscard]] std::size_t latency_samples() const noexcept override;

    /// 前のブロックの結果を受け取り、このブロックを依頼する。ホストを待たない。
    /// @return 失敗したら理由の区分（ホストの中のプラグインの失敗は kFailed、ホストの終了は
    ///         kHostLost、期限に間に合わないことが続いたら kNotResponding）。失敗の後は、同じ
    ///         区分を返し続ける
    [[nodiscard]] audio_core::PluginProcessStatus process(
        const audio_core::PluginProcessContext& context) noexcept VOCROZ_NONBLOCKING override;

    /// ホストのプロセスが終了したことを知らせる。次の process() から kHostLost を返す。
    /// スレッド安全性: どのスレッドからも呼び出し可能（ホストを見張るスレッドから呼ぶ）。
    void mark_host_lost() noexcept;

    /// @return 失敗した理由。失敗していなければ kNone
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] IsolationFault fault() const noexcept;

    /// @return ホストが間に合わず無音にしたブロックの累計（ログと実測のため）
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] std::uint64_t late_blocks() const noexcept;

private:
    IsolatedPluginProcessor(std::unique_ptr<SharedBlockMemory> memory,
                            std::unique_ptr<BlockSignal> request_signal,
                            IsolatedBlockChannel channel, Config config);

    // 失敗の理由を記録し（最初の理由を残す）、残った理由の処理の結果を返す。
    [[nodiscard]] audio_core::PluginProcessStatus fail(IsolationFault cause) noexcept
        VOCROZ_NONBLOCKING;
    [[nodiscard]] audio_core::PluginProcessStatus on_late(
        const audio_core::PluginProcessContext& context,
        std::size_t frames) noexcept VOCROZ_NONBLOCKING;
    void submit(const audio_core::PluginProcessContext& context,
                std::size_t frames) noexcept VOCROZ_NONBLOCKING;
    void reset_fifo() noexcept VOCROZ_NONBLOCKING;
    void push_output(std::size_t frames) noexcept VOCROZ_NONBLOCKING;
    void pop_output(const audio_core::PluginProcessContext& context,
                    std::size_t frames) noexcept VOCROZ_NONBLOCKING;

    std::unique_ptr<SharedBlockMemory> memory_;
    std::unique_ptr<BlockSignal> request_signal_;
    IsolatedBlockChannel channel_;
    Config config_;

    // ここから下はオーディオスレッドだけが読み書きする。
    std::uint64_t sent_seq_ = 0;
    bool in_flight_ = false;
    std::size_t in_flight_frames_ = 0;
    bool resync_ = true;
    std::size_t late_score_ = 0;
    std::vector<float> fifo_[kIsolatedMaxChannels];
    std::size_t fifo_read_ = 0;
    std::size_t fifo_level_ = 0;
    std::vector<audio_core::MidiEvent> pending_midi_;
    std::size_t pending_midi_count_ = 0;

    // どのスレッドからも読む。
    std::atomic<bool> host_lost_{false};
    std::atomic<IsolationFault> fault_{IsolationFault::kNone};
    std::atomic<std::uint64_t> late_blocks_{0};
};

}  // namespace vocroz::plugin_host
