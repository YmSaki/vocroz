// SPDX-License-Identifier: AGPL-3.0-only
//
// video_streamer.h の実装。

#include "vocroz/video/video_streamer.h"

#include <algorithm>
#include <type_traits>
#include <utility>

#include "vocroz/video/constants.h"
#include "vocroz/video/frame_drop_policy.h"

#include "wire/mpegts_muxer.h"

namespace vocroz::video {
namespace {

// エンジンのサンプル位置（48 kHz）を 90 kHz に換算する比（90000 / 48000 = 15 / 8）。
constexpr std::int64_t kPtsNumerator = 15;
constexpr std::int64_t kPtsDenominator = 8;
static_assert(kVideoTimescale * kPtsNumerator / kPtsDenominator ==
              static_cast<std::int64_t>(wire::kTsClockRate));

bool is_idr(const EncodedVideoFrame& frame) noexcept {
    return frame.idr;
}

}  // namespace

VideoStreamer::VideoStreamer(Ports ports) : ports_(ports) {}

VideoStreamer::~VideoStreamer() = default;

// --- コントロールスレッド ---

void VideoStreamer::start(const StreamTarget& target, const VideoCanvas& canvas) {
    const std::lock_guard lock(mutex_);
    active_ = true;
    commands_.emplace_back(StartCommand{target, canvas});
}

void VideoStreamer::stop() {
    std::size_t canceled = 0;
    {
        const std::lock_guard lock(mutex_);
        // まだ取り込まれていない開始の求めは取り消すだけにする（つながない）。
        const auto before = commands_.size();
        std::erase_if(commands_,
                      [](const Command& c) { return std::holds_alternative<StartCommand>(c); });
        canceled = before - commands_.size();
        if (active_) {
            commands_.emplace_back(StopCommand{});
        }
        active_ = false;
        connected_canvas_.reset();
        queue_.clear();
    }
    // 開始の求めには必ず結果を返す（pa-engine は結果が届くまで送信中として扱うため）。
    for (std::size_t i = 0; i < canceled; ++i) {
        report(StreamEvent::kStopped);
    }
}

void VideoStreamer::test(const StreamTarget& target) {
    const std::lock_guard lock(mutex_);
    commands_.emplace_back(TestCommand{target});
}

std::vector<VideoStreamReport> VideoStreamer::take_reports() {
    const std::lock_guard lock(mutex_);
    return std::exchange(reports_, {});
}

bool VideoStreamer::active() const {
    const std::lock_guard lock(mutex_);
    return active_;
}

// --- エンコードスレッド ---

std::optional<VideoCanvas> VideoStreamer::media_request() const {
    const std::lock_guard lock(mutex_);
    return connected_canvas_;
}

bool VideoStreamer::take_idr_request() {
    const std::lock_guard lock(mutex_);
    return std::exchange(idr_requested_, false);
}

void VideoStreamer::push_video(const EncodedVideoFrame& frame) {
    const std::lock_guard lock(mutex_);
    if (!connected_canvas_) {
        return;
    }
    // 送信スレッドが遅れている。古いフレームから送っても受信側の遅れが延びるだけなので、
    // 溜めたものを捨て、次の IDR から送り直す。
    const auto first = std::find_if(queue_.begin(), queue_.end(), [](const Media& m) {
        return std::holds_alternative<EncodedVideoFrame>(m);
    });
    if (first != queue_.end() && frame.timestamp - std::get<EncodedVideoFrame>(*first).timestamp >
                                     kMaxQueuedSeconds * kVideoTimescale) {
        drop_queue_locked();
    }
    queue_.emplace_back(frame);
}

void VideoStreamer::push_audio(const EncodedAudioFrame& frame) {
    const std::lock_guard lock(mutex_);
    if (connected_canvas_) {
        queue_.emplace_back(frame);
    }
}

void VideoStreamer::fail_media(StreamFailure failure) {
    const std::lock_guard lock(mutex_);
    if (connected_canvas_) {
        media_failure_ = failure;
        connected_canvas_.reset();
        queue_.clear();
    }
}

void VideoStreamer::drop_queue_locked() {
    for (const auto& media : queue_) {
        if (std::holds_alternative<EncodedVideoFrame>(media)) {
            ++queue_dropped_video_;
        } else {
            ++queue_dropped_audio_;
        }
    }
    queue_.clear();
    idr_requested_ = true;
    resync_ = true;
}

// --- 送信スレッド ---

bool VideoStreamer::send_step() {
    std::optional<Command> command;
    std::optional<StreamFailure> failure;
    std::optional<Media> media;
    {
        const std::lock_guard lock(mutex_);
        stats_.dropped_video += std::exchange(queue_dropped_video_, 0);
        stats_.dropped_audio += std::exchange(queue_dropped_audio_, 0);
        if (std::exchange(resync_, false)) {
            // 待ち行列を捨てた後のフレームは、捨てたフレームを参照するので次の IDR まで送れない。
            dropping_until_idr_ = true;
        }
        if (!commands_.empty()) {
            command = std::move(commands_.front());
            commands_.pop_front();
        } else if (media_failure_) {
            failure = std::exchange(media_failure_, std::nullopt);
        } else if (!queue_.empty()) {
            media = std::move(queue_.front());
            queue_.pop_front();
        }
    }
    if (command) {
        std::visit(
            [this](const auto& c) {
                using T = std::decay_t<decltype(c)>;
                if constexpr (std::is_same_v<T, StartCommand>) {
                    run(c);
                } else if constexpr (std::is_same_v<T, StopCommand>) {
                    if (publisher_) {
                        disconnect();
                        report(StreamEvent::kStopped);
                    }
                } else {
                    static_assert(std::is_same_v<T, TestCommand>);
                    run_test(c);
                }
            },
            *command);
        return true;
    }
    if (failure) {
        if (publisher_) {
            fail(*failure);
        }
        return true;
    }
    if (media) {
        if (publisher_) {
            send_media(*media);
        }
        return true;
    }
    return false;
}

void VideoStreamer::run(const StartCommand& command) {
    if (publisher_) {
        disconnect();
        report(StreamEvent::kStopped);
    }
    auto connected = ports_.publishers.connect(command.target);
    const std::lock_guard lock(mutex_);
    if (!active_) {
        // 接続を待つ間に止められた。つながっていても送らずに切る。
        reports_.push_back(VideoStreamReport{StreamEvent::kStopped, std::nullopt});
        return;
    }
    if (!connected) {
        active_ = false;
        reports_.push_back(VideoStreamReport{StreamEvent::kFailed, connected.error()});
        return;
    }
    publisher_ = std::move(connected).value();
    muxer_ = std::make_unique<wire::MpegTsMuxer>();
    base_.reset();
    dropping_until_idr_ = true;
    connected_canvas_ = command.canvas;
    // 受信側は IDR からしか復号できないので、すぐに IDR を求める。
    idr_requested_ = true;
    queue_.clear();
    reports_.push_back(VideoStreamReport{StreamEvent::kStarted, std::nullopt});
}

void VideoStreamer::run_test(const TestCommand& command) {
    auto connected = ports_.publishers.connect(command.target);
    if (!connected) {
        report(StreamEvent::kTestFailed, connected.error());
        return;
    }
    // 接続できたことだけを確かめ、何も送らずに切る。
    connected.value().reset();
    report(StreamEvent::kTestSucceeded);
}

void VideoStreamer::disconnect() {
    {
        const std::lock_guard lock(mutex_);
        connected_canvas_.reset();
        queue_.clear();
    }
    publisher_.reset();
    muxer_.reset();
    base_.reset();
}

void VideoStreamer::fail(StreamFailure failure) {
    {
        const std::lock_guard lock(mutex_);
        active_ = false;
    }
    disconnect();
    report(StreamEvent::kFailed, failure);
}

void VideoStreamer::send_media(const Media& media) {
    if (const auto* video = std::get_if<EncodedVideoFrame>(&media)) {
        send_video(*video);
    } else {
        send_audio(std::get<EncodedAudioFrame>(media));
    }
}

void VideoStreamer::send_video(const EncodedVideoFrame& frame) {
    const auto decision =
        FrameDropPolicy::decide_publish(dropping_until_idr_, is_idr(frame), false);
    if (!decision.send) {
        ++stats_.dropped_video;
        return;
    }
    if (!base_) {
        base_ = frame.timestamp;
    }
    packets_.clear();
    if (!muxer_->write_video(frame.data, to_pts(frame.timestamp), frame.idr, packets_)) {
        ++stats_.dropped_video;
        return;
    }
    dropping_until_idr_ = false;
    if (!send_packets()) {
        // 送れなかったフレームの後ろは、次の IDR まで復号できない。
        ++stats_.dropped_video;
        dropping_until_idr_ =
            FrameDropPolicy::decide_publish(false, is_idr(frame), true).dropping_until_idr;
    }
}

void VideoStreamer::send_audio(const EncodedAudioFrame& frame) {
    // 送り始めの IDR より前と、映像を捨てている間の音声は送らない（受信側は映像の IDR から
    // 再生を始める）。
    if (!base_ || dropping_until_idr_ || frame.timestamp < *base_) {
        ++stats_.dropped_audio;
        return;
    }
    packets_.clear();
    if (!muxer_->write_audio(frame.data, to_pts(frame.timestamp), packets_) || !send_packets()) {
        ++stats_.dropped_audio;
    }
}

bool VideoStreamer::send_packets() {
    const auto sent = publisher_->send(packets_);
    if (sent) {
        stats_.sent_bytes += packets_.size();
        return true;
    }
    if (sent.error() == VideoIoError::kBufferFull) {
        const std::lock_guard lock(mutex_);
        idr_requested_ = true;
        return false;
    }
    fail(StreamFailure::kConnectionLost);
    return false;
}

std::uint64_t VideoStreamer::to_pts(std::int64_t timestamp) const noexcept {
    const std::int64_t offset = (timestamp - *base_) * kPtsNumerator / kPtsDenominator;
    return (kInitialPts + static_cast<std::uint64_t>(offset)) & wire::kTsTimestampMask;
}

// --- どのスレッドからも ---

void VideoStreamer::report(StreamEvent event, std::optional<StreamFailure> failure) {
    const std::lock_guard lock(mutex_);
    reports_.push_back(VideoStreamReport{event, failure});
}

}  // namespace vocroz::video
