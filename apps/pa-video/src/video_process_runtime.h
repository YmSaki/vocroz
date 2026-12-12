// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video のコントロールスレッドの仕事（docs/adr/0046-video-architecture.md）。
// - pa-engine とのパイプにつながったら hello を送り、以後 kHeartbeatInterval ごとに heartbeat を
//   送る。pa-engine はこれが途切れたらハングとみなして終わらせる
// - pa-engine から shutdown を受けたか、パイプが切れたら、止まるよう知らせる
// - pa-engine から受けた録画の開始、停止、復旧を、録画（VideoRecorder）に渡し、録画の結果を
//   pa-engine へ送る。録画と外部出力の音声のリングは、録画のエンコードスレッドが読む
// - pa-engine から受けた外部出力の開始、停止、接続テストを、外部出力（VideoStreamer）に渡し、
//   結果を pa-engine へ送る。宛先は passphrase を含むので、ログには出さない
// - pa-engine から受けた番組の状態とプレビューの購読を、映像のパイプライン（VideoPipeline）に
//   反映する。受信スレッドは最新の値を預けるだけにし、反映はコントロールスレッドで行う
//   （ソースの取り込みの開始と破棄はコントロールスレッドで行う約束のため）
// - パイプラインからのソースの取り込みの状態と、プレビューの JPEG を pa-engine へ送る
// - 合成の部品（GPU のデバイス）を、起動したときと、デバイスが失われたときに作り直す。作れなければ
//   kRendererRetryInterval ごとに作り直す
// - 合成の遅れで飛ばした周期と、エンコーダーに渡せずに捨てたフレームが増えていれば、
//   kFrameStatsLogInterval ごとにログに出す（高負荷の試験の記録。音声への影響と並べて読むため）
// - 録画中か外部出力中にキャンバスの大きさかフレームレートが変わったら、録画と外部出力を止める
//   （エンコーダーは作ったときの大きさでしかエンコードできない）。ファイルはそこまでで正しく閉じる
// 合成スレッド、エンコードスレッド、録画の書き出しスレッド、外部出力の送信スレッドは持たない
// （コンポジションルートが回す）。
// OS に依存しないので、Linux の CI で単体テストする。
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "vocroz/common/ports/clock.h"
#include "vocroz/common/ports/logger.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/control_protocol/ports/message_listener.h"
#include "vocroz/video/link_messages.h"
#include "vocroz/video/program_state.h"
#include "vocroz/video/video_canvas.h"
#include "vocroz/video/video_pipeline.h"
#include "vocroz/video/video_recorder.h"
#include "vocroz/video/video_streamer.h"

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
        const common::Clock& clock;
        common::Logger& logger;
        /// 映像のパイプライン（合成スレッドと共有する）。
        video::VideoPipeline& pipeline;
        /// 合成の部品の作成。
        RendererFactory& renderers;
        /// 録画（エンコードスレッドと書き出しスレッドと共有する）。
        video::VideoRecorder& recorder;
        /// 外部出力（エンコードスレッドと送信スレッドと共有する）。
        video::VideoStreamer& streamer;
    };

    explicit VideoProcessRuntime(Ports ports);

    /// hello を送り、合成の部品を作る。パイプにつながった直後に 1 回だけ呼ぶ。
    /// hello を送れなければ止まるよう知らせる。
    void start();

    /// 周期処理（kControlTickInterval ごと）。heartbeat の時刻なら送り、受け取った状態を
    /// パイプラインに、録画の求めを録画に渡し、パイプラインと録画の知らせを送る。
    void tick();

    /// 録画中なら止める（pa-engine の shutdown を受けた後、ファイルを正しく閉じるため）。
    /// 外部出力も止める（受信側に切断を伝えるため）。
    void stop_recording();

    /// 録画の結果だけを送る（終了の前に、録画を閉じ終えるのを待つ間に呼ぶ）。
    void send_recording_reports();

    /// 録画を始めてから、止まった（または失敗した）知らせをまだ受けていなければ true。
    [[nodiscard]] bool recording() const noexcept {
        return recording_.has_value();
    }

    /// 止まるよう知らされていれば true（shutdown を受けたか、パイプが切れた）。
    [[nodiscard]] bool stop_requested() const noexcept {
        return stop_requested_.load(std::memory_order_acquire);
    }

    /// pa-engine の shutdown を受けたなら true（正常終了）。
    [[nodiscard]] bool shutdown_received() const noexcept {
        return shutdown_received_.load(std::memory_order_acquire);
    }

    // --- control_protocol::MessageListener（パイプの受信スレッド） ---
    void on_message(std::string_view message) override;
    void on_closed() override;

private:
    void send_heartbeat();
    void apply_inbox();
    /// 届いた順にすべて渡す求め（録画と外部出力）。
    using OrderedCommand = std::variant<video::VideoRecordingStart, video::VideoRecordingStop,
                                        video::VideoRecoveryRequest, video::VideoStreamStart,
                                        video::VideoStreamStop, video::VideoStreamTest>;

    void apply_command(const OrderedCommand& command);
    void send_stream_reports();
    void maintain_renderer();
    void send_reports();
    void log_frame_stats();
    void send(const video::VideoToEngineMessage& message);

    Ports ports_;
    common::Clock::TimePoint next_heartbeat_{};
    std::uint64_t heartbeat_sequence_ = 0;
    // 最後に反映したキャンバス（まだ状態を受けていなければ std::nullopt）。
    std::optional<video::VideoCanvas> canvas_;
    // 録画中のファイルとキャンバス。
    struct ActiveRecording {
        std::string path;
        video::VideoCanvas canvas;
    };
    std::optional<ActiveRecording> recording_;
    // 外部出力を始めてから、止まった（失敗した）知らせを受けるまでのキャンバス。
    std::optional<video::VideoCanvas> stream_canvas_;
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> shutdown_received_{false};
    // 合成の部品を作り直す必要がある（起動直後、作れなかった、デバイスが失われた）。
    bool needs_renderer_ = true;
    common::Clock::TimePoint next_renderer_attempt_{};
    common::Clock::TimePoint next_frame_stats_log_{};
    // 最後にログに出したときのパイプラインの観測値。
    video::PipelineStats logged_stats_{};
    // 受信スレッドが預けた、まだ反映していない値（最新だけを残す）。
    std::mutex inbox_mutex_;
    std::optional<video::VideoProgramState> inbox_state_;
    std::optional<bool> inbox_preview_;
    // 受信スレッドが預けた録画と外部出力の求め（届いた順に渡す）。
    std::vector<OrderedCommand> inbox_commands_;
};

}  // namespace vocroz::pa_video
