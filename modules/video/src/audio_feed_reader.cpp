// SPDX-License-Identifier: AGPL-3.0-only
//
// AudioFeedReader の実装。

#include "vocroz/video/audio_feed_reader.h"

#include <algorithm>
#include <atomic>

#include "detail/audio_feed_layout.h"

namespace vocroz::video {
namespace {

// シーケンスロックの読み直しの上限。書き手は 1 回のコールバックに 1 回しか書かないので、
// 続けて書き換えの途中に当たることはまずない。上限を置くのは、書き手のプロセスのメモリが
// 壊れてシーケンスが奇数のまま止まっても、読み手が回り続けないため。
constexpr int kAnchorReadAttempts = 4;

}  // namespace

AudioFeedReader::AudioFeedReader(AudioFeedRing ring) noexcept : ring_(ring), read_index_(0) {
    skip_to_latest();
}

std::optional<AudioFeedBlock> AudioFeedReader::read(std::span<float> left,
                                                    std::span<float> right) noexcept {
    if (left.size() < kAudioFeedFramesPerSlot || right.size() < kAudioFeedFramesPerSlot) {
        return std::nullopt;
    }
    detail::AudioFeedHeader& header = *ring_.header_;
    const std::uint64_t write_index = header.write_index.load(std::memory_order_acquire);
    if (write_index == read_index_) {
        return std::nullopt;
    }
    // 書き手は読み手の位置から容量より先には書かない。超えていれば位置が壊れているので、
    // 中身を信用せずに書き込み位置まで飛ばす。
    if (write_index - read_index_ > kAudioFeedSlotCount) {
        skip_to_latest();
        return std::nullopt;
    }
    const detail::AudioFeedSlot& slot = ring_.slots_[read_index_ % kAudioFeedSlotCount];
    const std::size_t frames =
        std::min(static_cast<std::size_t>(slot.frames), kAudioFeedFramesPerSlot);
    std::copy_n(slot.left.begin(), frames, left.begin());
    std::copy_n(slot.right.begin(), frames, right.begin());
    const AudioFeedBlock block{slot.first_sample, frames};
    ++read_index_;
    // スロットを読み終えてから位置を進める。書き手は acquire で位置を読んでから上書きする。
    header.read_index.store(read_index_, std::memory_order_release);
    return block;
}

void AudioFeedReader::skip_to_latest() noexcept {
    detail::AudioFeedHeader& header = *ring_.header_;
    read_index_ = header.write_index.load(std::memory_order_acquire);
    header.read_index.store(read_index_, std::memory_order_release);
}

std::optional<audio_core::SampleClockAnchor> AudioFeedReader::read_anchor() const noexcept {
    const detail::AudioFeedHeader& header = *ring_.header_;
    for (int attempt = 0; attempt < kAnchorReadAttempts; ++attempt) {
        const std::uint64_t before = header.anchor_sequence.load(std::memory_order_acquire);
        if (before == 0) {
            return std::nullopt;
        }
        if (before % 2 != 0) {
            continue;
        }
        const audio_core::SampleClockAnchor anchor{
            header.anchor_sample.load(std::memory_order_relaxed),
            header.anchor_counter.load(std::memory_order_relaxed)};
        std::atomic_thread_fence(std::memory_order_acquire);
        if (header.anchor_sequence.load(std::memory_order_relaxed) == before) {
            return anchor;
        }
    }
    return std::nullopt;
}

std::uint64_t AudioFeedReader::dropped_blocks() const noexcept {
    return ring_.dropped_blocks();
}

}  // namespace vocroz::video
