// SPDX-License-Identifier: AGPL-3.0-only
//
// composed_frame_queue.h の実装。

#include "vocroz/video/composed_frame_queue.h"

#include <utility>

namespace vocroz::video {

void ComposedFrameQueue::open() {
    open_.store(true, std::memory_order_release);
}

void ComposedFrameQueue::close() {
    open_.store(false, std::memory_order_release);
    const std::lock_guard lock(mutex_);
    for (auto& slot : slots_) {
        slot.reset();
    }
    head_ = 0;
    count_ = 0;
}

bool ComposedFrameQueue::try_push(ComposedFrame frame) {
    if (!is_open()) {
        return false;
    }
    // 合成スレッドはエンコードスレッドを待たない。取り出しの最中なら、このフレームは捨てる。
    const std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock() || !FrameDropPolicy::admit_encoder_frame(count_)) {
        return false;
    }
    slots_[(head_ + count_) % slots_.size()] = std::move(frame);
    ++count_;
    return true;
}

std::optional<ComposedFrame> ComposedFrameQueue::pop() {
    const std::lock_guard lock(mutex_);
    if (count_ == 0) {
        return std::nullopt;
    }
    std::optional<ComposedFrame> frame = std::move(slots_[head_]);
    slots_[head_].reset();
    head_ = (head_ + 1) % slots_.size();
    --count_;
    return frame;
}

std::size_t ComposedFrameQueue::size() {
    const std::lock_guard lock(mutex_);
    return count_;
}

}  // namespace vocroz::video
