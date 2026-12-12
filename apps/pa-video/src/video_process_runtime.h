// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video のコントロールスレッドの仕事（docs/adr/0046-video-architecture.md）。
// - pa-engine とのパイプにつながったら hello を送り、以後 kHeartbeatInterval ごとに heartbeat を
//   送る。pa-engine はこれが途切れたらハングとみなして終わらせる
// - pa-engine から shutdown を受けたか、パイプが切れたら、止まるよう知らせる
// - 録画と外部出力の音声のリングを読み、スロットを空ける。読んだ音声を使うエンコードは V7 で
//   足す。それまでは読んで捨て、サンプル位置の飛び（pa-engine が捨てたブロック）を数える
// OS に依存しないので、Linux の CI で単体テストする。
#pragma once

#include <atomic>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "vocroz/common/ports/clock.h"
#include "vocroz/common/ports/logger.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/control_protocol/ports/message_listener.h"
#include "vocroz/video/audio_feed_reader.h"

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
    };

    explicit VideoProcessRuntime(Ports ports);

    /// hello を送る。パイプにつながった直後に 1 回だけ呼ぶ。
    /// 送れなければ止まるよう知らせる。
    void start();

    /// 周期処理（kControlTickInterval ごと）。heartbeat の時刻なら送り、リングを読む。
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
};

}  // namespace vocroz::pa_video
