// SPDX-License-Identifier: AGPL-3.0-only
//
// video_process_runtime.h の実装。

#include "video_process_runtime.h"

#include <type_traits>
#include <utility>
#include <variant>

#include "vocroz/video/audio_feed_ring.h"
#include "vocroz/video/link_codec.h"
#include "vocroz/video/link_messages.h"

#include "video_constants.h"

namespace vocroz::pa_video {

VideoProcessRuntime::VideoProcessRuntime(Ports ports)
    : ports_(ports),
      left_(video::kAudioFeedFramesPerSlot),
      right_(video::kAudioFeedFramesPerSlot) {}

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
    drain_feed();
    apply_inbox();
    maintain_renderer();
    ports_.pipeline.release_retired();
    send_reports();
}

void VideoProcessRuntime::apply_inbox() {
    std::optional<video::VideoProgramState> state;
    std::optional<bool> preview;
    {
        const std::lock_guard lock(inbox_mutex_);
        state = std::exchange(inbox_state_, std::nullopt);
        preview = std::exchange(inbox_preview_, std::nullopt);
    }
    if (state) {
        ports_.pipeline.apply_state(*state);
    }
    if (preview) {
        ports_.pipeline.set_preview_enabled(*preview);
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
    std::vector<video::VideoToEngineMessage> replies;
    {
        const std::lock_guard lock(inbox_mutex_);
        replies.swap(inbox_replies_);
    }
    for (const auto& reply : replies) {
        send(reply);
    }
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

void VideoProcessRuntime::drain_feed() {
    while (const auto block = ports_.feed.read(left_, right_)) {
        if (next_sample_ && block->first_sample != *next_sample_) {
            ++gaps_;
        }
        next_sample_ = block->first_sample + block->frames;
        ++blocks_read_;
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
            } else if constexpr (std::is_same_v<T, video::VideoRecordingStart>) {
                // エンコーダーと録画ファイルの部品をまだ組み込んでいないので、録画は始めずに
                // 失敗を返す。pa-engine は録画を STOPPED のままにして利用者に知らせる。
                const std::lock_guard lock(inbox_mutex_);
                inbox_replies_.emplace_back(
                    video::VideoRecordingReport{std::move(m.path), video::RecordingEvent::kFailed,
                                                video::RecordingFailure::kEncoderUnavailable});
            } else if constexpr (std::is_same_v<T, video::VideoRecoveryRequest>) {
                // 同じ理由で、復旧も行わずに失敗を返す。目印は残るので、組み込んだ後の起動で
                // 復旧できる。
                const std::lock_guard lock(inbox_mutex_);
                inbox_replies_.emplace_back(
                    video::VideoRecoveryReport{std::move(m.path), video::RecoveryOutcome::kFailed});
            } else {
                // 録画していないので、止めるものがない。
                static_assert(std::is_same_v<T, video::VideoRecordingStop>);
            }
        },
        decoded.value());
}

void VideoProcessRuntime::on_closed() {
    // pa-engine が終わったか、pa-engine が pa-video を見限った。どちらでも続ける意味がない。
    stop_requested_.store(true, std::memory_order_release);
}

}  // namespace vocroz::pa_video
