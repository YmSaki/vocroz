// SPDX-License-Identifier: AGPL-3.0-only
//
// video_process_runtime.h の実装。

#include "video_process_runtime.h"

#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "vocroz/video/link_codec.h"
#include "vocroz/video/link_messages.h"

#include "video_constants.h"

namespace vocroz::pa_video {

VideoProcessRuntime::VideoProcessRuntime(Ports ports) : ports_(ports) {}

void VideoProcessRuntime::start() {
    if (!ports_.link.send(video::encode_video_to_engine(video::VideoHello{}))) {
        ports_.logger.log(common::LogLevel::kError, "pa-engine に接続を知らせられません");
        stop_requested_.store(true, std::memory_order_release);
        return;
    }
    next_heartbeat_ = ports_.clock.now() + video::kHeartbeatInterval;
    next_renderer_attempt_ = ports_.clock.now();
    maintain_renderer();
}

void VideoProcessRuntime::tick() {
    if (ports_.clock.now() >= next_heartbeat_) {
        send_heartbeat();
    }
    apply_inbox();
    maintain_renderer();
    ports_.pipeline.release_retired();
    send_reports();
    if (ports_.clock.now() >= next_frame_stats_log_) {
        next_frame_stats_log_ = ports_.clock.now() + kFrameStatsLogInterval;
        log_frame_stats();
    }
}

void VideoProcessRuntime::log_frame_stats() {
    const video::PipelineStats stats = ports_.pipeline.stats();
    const std::uint64_t skipped = stats.skipped - logged_stats_.skipped;
    const std::uint64_t dropped = stats.encoder_dropped - logged_stats_.encoder_dropped;
    if (skipped == 0 && dropped == 0) {
        return;
    }
    logged_stats_ = stats;
    // 前回の行からの増分と、起動からの累計を 1 行に並べる。試験では、この行の時刻と pa-engine の
    // XRUN の行を突き合わせて、映像を捨てている間に音が途切れていないかを読む。
    ports_.logger.log(common::LogLevel::kInfo,
                      "映像のフレームを捨てました: 合成の遅れで飛ばした周期 " +
                          std::to_string(skipped) + "、エンコーダーに渡せずに捨てたフレーム " +
                          std::to_string(dropped) + "（起動から: 合成 " +
                          std::to_string(stats.composed) + "、飛ばした周期 " +
                          std::to_string(stats.skipped) + "、捨てたフレーム " +
                          std::to_string(stats.encoder_dropped) + "）");
}

void VideoProcessRuntime::apply_inbox() {
    std::optional<video::VideoProgramState> state;
    std::optional<bool> preview;
    std::vector<OrderedCommand> commands;
    {
        const std::lock_guard lock(inbox_mutex_);
        state = std::exchange(inbox_state_, std::nullopt);
        preview = std::exchange(inbox_preview_, std::nullopt);
        commands.swap(inbox_commands_);
    }
    if (state) {
        canvas_ = state->canvas;
        if (recording_ && recording_->canvas != state->canvas) {
            ports_.logger.log(common::LogLevel::kWarning,
                              "録画中にキャンバスが変わったため、録画を止めます");
            ports_.recorder.stop();
        }
        if (stream_canvas_ && *stream_canvas_ != state->canvas) {
            ports_.logger.log(common::LogLevel::kWarning,
                              "外部出力中にキャンバスが変わったため、外部出力を止めます");
            ports_.streamer.stop();
        }
        ports_.pipeline.apply_state(*state);
    }
    if (preview) {
        ports_.pipeline.set_preview_enabled(*preview);
    }
    for (const auto& command : commands) {
        apply_command(command);
    }
}

void VideoProcessRuntime::apply_command(const OrderedCommand& command) {
    if (const auto* start = std::get_if<video::VideoStreamStart>(&command)) {
        if (!canvas_) {
            // 録画と同じく、大きさが分からないので始めない。
            send(video::VideoStreamReport{video::StreamEvent::kFailed,
                                          video::StreamFailure::kEncodeFailed});
            return;
        }
        ports_.streamer.start(start->target, *canvas_);
        stream_canvas_ = *canvas_;
        return;
    }
    if (std::holds_alternative<video::VideoStreamStop>(command)) {
        ports_.streamer.stop();
        return;
    }
    if (const auto* test = std::get_if<video::VideoStreamTest>(&command)) {
        ports_.streamer.test(test->target);
        return;
    }
    if (const auto* start = std::get_if<video::VideoRecordingStart>(&command)) {
        if (!canvas_) {
            // pa-engine は接続の直後に状態を送るので、ここには来ないはず。大きさが分からないので
            // 始めない。
            send(video::VideoRecordingReport{start->path, video::RecordingEvent::kFailed,
                                             video::RecordingFailure::kEncodeFailed});
            return;
        }
        ports_.recorder.start(start->path, *canvas_);
        // 録画中の開始の求めは録画が断り、今の録画を続けるので、今の録画を覚えたままにする。
        if (!recording_) {
            recording_ = ActiveRecording{start->path, *canvas_};
        }
    } else if (std::holds_alternative<video::VideoRecordingStop>(command)) {
        ports_.recorder.stop();
    } else {
        ports_.recorder.recover(std::get<video::VideoRecoveryRequest>(command).path);
    }
}

void VideoProcessRuntime::stop_recording() {
    if (recording_) {
        ports_.recorder.stop();
    }
    if (stream_canvas_) {
        ports_.streamer.stop();
    }
}

void VideoProcessRuntime::send_stream_reports() {
    for (auto& report : ports_.streamer.take_reports()) {
        if (report.event == video::StreamEvent::kStopped ||
            report.event == video::StreamEvent::kFailed) {
            stream_canvas_.reset();
        }
        send(report);
    }
}

void VideoProcessRuntime::send_recording_reports() {
    for (auto& report : ports_.recorder.take_reports()) {
        if (const auto* recorded = std::get_if<video::VideoRecordingReport>(&report);
            recorded && recorded->event != video::RecordingEvent::kStarted && recording_ &&
            recorded->path == recording_->path) {
            recording_.reset();
        }
        std::visit([this](auto& message) { send(std::move(message)); }, report);
    }
}

void VideoProcessRuntime::maintain_renderer() {
    if (ports_.pipeline.device_lost() && !needs_renderer_) {
        ports_.logger.log(common::LogLevel::kWarning,
                          "GPU のデバイスが失われたため、合成の部品を作り直します");
        needs_renderer_ = true;
        next_renderer_attempt_ = ports_.clock.now();
    }
    if (!needs_renderer_ || ports_.clock.now() < next_renderer_attempt_) {
        return;
    }
    auto renderer = ports_.renderers.create_renderer();
    if (!renderer) {
        // GPU のドライバーの更新の途中などで作れないことがある。音声のリングは読み続け、
        // 間をおいて作り直す。
        ports_.logger.log(common::LogLevel::kWarning, "GPU のデバイスを作れません");
        next_renderer_attempt_ = ports_.clock.now() + kRendererRetryInterval;
        return;
    }
    ports_.pipeline.replace_renderer(std::move(*renderer));
    needs_renderer_ = false;
}

void VideoProcessRuntime::send_reports() {
    send_recording_reports();
    send_stream_reports();
    for (auto& report : ports_.pipeline.take_source_reports()) {
        send(video::VideoSourceReport{std::move(report.source_id), report.event});
    }
    if (const auto jpeg = ports_.pipeline.take_preview()) {
        send(video::make_preview_frame(*jpeg));
    }
}

void VideoProcessRuntime::send(const video::VideoToEngineMessage& message) {
    if (!ports_.link.send(video::encode_video_to_engine(message))) {
        // 送れないのはパイプが閉じたとき。pa-engine がいないので終わる。
        stop_requested_.store(true, std::memory_order_release);
    }
}

void VideoProcessRuntime::send_heartbeat() {
    // 周期は前の予定から数える。tick が遅れても、送る間隔が少しずつ延びていかないように。
    // 大きく遅れたとき（スリープからの復帰など）は今から数え直し、続けて送らない。
    const auto now = ports_.clock.now();
    next_heartbeat_ += video::kHeartbeatInterval;
    if (next_heartbeat_ <= now) {
        next_heartbeat_ = now + video::kHeartbeatInterval;
    }
    if (!ports_.link.send(
            video::encode_video_to_engine(video::VideoHeartbeat{++heartbeat_sequence_}))) {
        // 送れないのはパイプが閉じたとき。pa-engine がいないので終わる。
        stop_requested_.store(true, std::memory_order_release);
    }
}

void VideoProcessRuntime::on_message(std::string_view message) {
    auto decoded = video::decode_engine_to_video(message);
    if (!decoded) {
        // 中身は記録しない。
        ports_.logger.log(common::LogLevel::kWarning,
                          "pa-engine からの不正なメッセージを捨てました");
        return;
    }
    std::visit(
        [this](auto& m) {
            using T = std::decay_t<decltype(m)>;
            if constexpr (std::is_same_v<T, video::VideoShutdown>) {
                shutdown_received_.store(true, std::memory_order_release);
                stop_requested_.store(true, std::memory_order_release);
            } else if constexpr (std::is_same_v<T, video::VideoStateUpdate>) {
                // 反映はコントロールスレッドで行う。間に合わなければ最新の状態だけを反映する。
                const std::lock_guard lock(inbox_mutex_);
                inbox_state_ = std::move(m.state);
            } else if constexpr (std::is_same_v<T, video::VideoPreviewRequest>) {
                const std::lock_guard lock(inbox_mutex_);
                inbox_preview_ = m.enabled;
            } else {
                // 録画と外部出力の求めは、番組の状態と違って最新だけでなく、届いた順にすべて
                // 渡す。
                const std::lock_guard lock(inbox_mutex_);
                inbox_commands_.emplace_back(std::move(m));
            }
        },
        decoded.value());
}

void VideoProcessRuntime::on_closed() {
    // pa-engine が終わったか、pa-engine が pa-video を見限った。どちらでも続ける意味がない。
    stop_requested_.store(true, std::memory_order_release);
}

}  // namespace vocroz::pa_video
