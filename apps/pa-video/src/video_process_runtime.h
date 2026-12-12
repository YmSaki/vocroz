// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video のコントロールスレッドの仕事（docs/adr/0046-video-architecture.md）。
// - pa-engine とのパイプにつながったら hello を送り、以後 kHeartbeatInterval ごとに heartbeat を
//   送る。pa-engine はこれが途切れたらハングとみなして終わらせる
// - pa-engine から shutdown を受けたか、パイプが切れたら、止まるよう知らせる
// - 録画と外部出力の音声のリングを読み、スロットを空ける。読んだ音声を使うエンコードは V7 で
//   足す。それまでは読んで捨て、サンプル位置の飛び（pa-engine が捨てたブロック）を数える
// - pa-engine から受けた番組の状態とプレビューの購読を、映像のパイプライン（VideoPipeline）に
//   反映する。受信スレッドは最新の値を預けるだけにし、反映はコントロールスレッドで行う
//   （ソースの取り込みの開始と破棄はコントロールスレッドで行う約束のため）
// - パイプラインからのソースの取り込みの状態と、プレビューの JPEG を pa-engine へ送る
// - 合成の部品（GPU のデバイス）を、起動したときと、デバイスが失われたときに作り直す。作れなければ
//   kRendererRetryInterval ごとに作り直す。その間も音声のリングは読み続ける
// 合成スレッドは持たない（コンポジションルートが回し、VideoPipeline::compose_tick() を呼ぶ）。
// OS に依存しないので、Linux の CI で単体テストする。
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

#include "vocroz/common/ports/clock.h"
#include "vocroz/common/ports/logger.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/control_protocol/ports/message_listener.h"
#include "vocroz/video/audio_feed_reader.h"
#include "vocroz/video/link_messages.h"
#include "vocroz/video/program_state.h"
#include "vocroz/video/video_pipeline.h"

#include "renderer_factory.h"

namespace vocroz::pa_video {

/// pa-video のコントロールスレッドの仕事。
/// スレッド安全性: start() と tick() はコントロールスレッドから呼ぶ。on_message() と on_closed() は
/// パイプの受信スレッドから呼ばれ、止まる知らせを立てるだけ。stop_requested() はどのスレッドからも
/// 呼び出し可能。
class VideoProcessRuntime final : public control_protocol::MessageListener {
public:
    /// 使う部品。どれもこのオブジェクトより長く生存させる。
    struct Ports {
        /// pa-engine とのパイプ（pa-video がクライアント）。
        control_protocol::MessageChannel& link;
        /// 録画と外部出力の音声のリングの読み手。
        video::AudioFeedReader& feed;
        const common::Clock& clock;
        common::Logger& logger;
        /// 映像のパイプライン（合成スレッドと共有する）。
        video::VideoPipeline& pipeline;
        /// 合成の部品の作成。
        RendererFactory& renderers;
    };

    explicit VideoProcessRuntime(Ports ports);

    /// hello を送り、合成の部品を作る。パイプにつながった直後に 1 回だけ呼ぶ。
    /// hello を送れなければ止まるよう知らせる。
    void start();

    /// 周期処理（kControlTickInterval ごと）。heartbeat の時刻なら送り、リングを読み、受け取った
    /// 状態をパイプラインに反映し、パイプラインの知らせを送る。
    void tick();

    /// 止まるよう知らされていれば true（shutdown を受けたか、パイプが切れた）。
    [[nodiscard]] bool stop_requested() const noexcept {
        return stop_requested_.load(std::memory_order_acquire);
    }

    /// pa-engine の shutdown を受けたなら true（正常終了）。
    [[nodiscard]] bool shutdown_received() const noexcept {
        return shutdown_received_.load(std::memory_order_acquire);
    }

    /// リングから読んだブロックの累計。
    [[nodiscard]] std::uint64_t blocks_read() const noexcept {
        return blocks_read_;
    }

    /// サンプル位置が前のブロックの続きでなかった回数（pa-engine が捨てた区間の数）。
    [[nodiscard]] std::uint64_t gaps() const noexcept {
        return gaps_;
    }

    // --- control_protocol::MessageListener（パイプの受信スレッド） ---
    void on_message(std::string_view message) override;
    void on_closed() override;

private:
    void send_heartbeat();
    void drain_feed();
    void apply_inbox();
    void maintain_renderer();
    void send_reports();
    void send(const video::VideoToEngineMessage& message);

    Ports ports_;
    common::Clock::TimePoint next_heartbeat_{};
    std::uint64_t heartbeat_sequence_ = 0;
    std::optional<std::uint64_t> next_sample_;
    std::uint64_t blocks_read_ = 0;
    std::uint64_t gaps_ = 0;
    std::vector<float> left_;
    std::vector<float> right_;
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> shutdown_received_{false};
    // 合成の部品を作り直す必要がある（起動直後、作れなかった、デバイスが失われた）。
    bool needs_renderer_ = true;
    common::Clock::TimePoint next_renderer_attempt_{};
    // 受信スレッドが預けた、まだ反映していない値（最新だけを残す）。
    std::mutex inbox_mutex_;
    std::optional<video::VideoProgramState> inbox_state_;
    std::optional<bool> inbox_preview_;
    // 受信スレッドが預けた、コントロールスレッドから送る返事（録画と復旧の結果）。
    std::vector<video::VideoToEngineMessage> inbox_replies_;
};

}  // namespace vocroz::pa_video
