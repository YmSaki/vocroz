// SPDX-License-Identifier: AGPL-3.0-only
//
// frame_drop_policy.h の実装。

#include "vocroz/video/frame_drop_policy.h"

namespace vocroz::video {

std::int64_t CompositionClock::tick_time(std::int64_t index) const noexcept {
    // 積を先に求めてから割り、周期ごとの切り捨ての誤差を溜めない。60 fps で 10 MHz の QPC でも、
    // 積が 64 ビットを超えるのは数万年後。
    return origin_qpc + index * qpc_frequency / static_cast<std::int64_t>(fps);
}

CompositionTick FrameDropPolicy::plan_tick(const CompositionClock& clock, std::int64_t next_index,
                                           std::int64_t now) noexcept {
    if (now < clock.tick_time(next_index)) {
        return CompositionTick{std::nullopt, 0, next_index};
    }
    // 時刻になった最も新しい周期 due を求める。tick_time(due) <= now < tick_time(due + 1)。
    const std::int64_t elapsed = now - clock.origin_qpc;
    std::int64_t due = elapsed * static_cast<std::int64_t>(clock.fps) / clock.qpc_frequency;
    // 割り算の切り捨てで tick_time とずれた分を直す。
    while (clock.tick_time(due + 1) <= now) {
        ++due;
    }
    while (due > next_index && clock.tick_time(due) > now) {
        --due;
    }
    return CompositionTick{due, static_cast<std::uint64_t>(due - next_index), due + 1};
}

bool FrameDropPolicy::admit_encoder_frame(std::size_t queued) noexcept {
    return queued < kEncoderQueueFrames;
}

bool FrameDropPolicy::recording_stalled(std::int64_t backlog) noexcept {
    return backlog > kRecordingBacklogLimit;
}

PublishDecision FrameDropPolicy::decide_publish(bool dropping_until_idr, bool is_idr,
                                                bool buffer_full) noexcept {
    if (buffer_full) {
        return PublishDecision{false, true};
    }
    if (dropping_until_idr && !is_idr) {
        return PublishDecision{false, true};
    }
    return PublishDecision{true, false};
}

}  // namespace vocroz::video
