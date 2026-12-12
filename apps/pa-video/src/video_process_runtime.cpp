// SPDX-License-Identifier: AGPL-3.0-only
//
// video_process_runtime.h の実装。

#include "video_process_runtime.h"

#include <variant>

#include "vocroz/video/audio_feed_ring.h"
#include "vocroz/video/link_codec.h"
#include "vocroz/video/link_messages.h"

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
}

void VideoProcessRuntime::tick() {
    if (ports_.clock.now() >= next_heartbeat_) {
        send_heartbeat();
    }
    drain_feed();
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
    const auto decoded = video::decode_engine_to_video(message);
    if (!decoded) {
        // 中身は記録しない。
        ports_.logger.log(common::LogLevel::kWarning,
                          "pa-engine からの不正なメッセージを捨てました");
        return;
    }
    if (std::holds_alternative<video::VideoShutdown>(decoded.value())) {
        shutdown_received_.store(true, std::memory_order_release);
        stop_requested_.store(true, std::memory_order_release);
    }
}

void VideoProcessRuntime::on_closed() {
    // pa-engine が終わったか、pa-engine が pa-video を見限った。どちらでも続ける意味がない。
    stop_requested_.store(true, std::memory_order_release);
}

}  // namespace vocroz::pa_video
