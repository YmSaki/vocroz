// SPDX-License-Identifier: AGPL-3.0-only
//
// AudioFeedWriter の実装。

#include "vocroz/video/audio_feed_writer.h"

#include <algorithm>
#include <atomic>
#include <utility>

#include "detail/audio_feed_layout.h"

namespace vocroz::video {

AudioFeedWriter::AudioFeedWriter(AudioFeedRing ring,
                                 std::shared_ptr<const void> memory_owner) noexcept
    : ring_(ring),
      memory_owner_(std::move(memory_owner)),
      // 同じリングに書き手を置き直したとき（タップの付け直し）は、前の書き手の続きから書く。
      write_index_(ring.header_->write_index.load(std::memory_order_relaxed)),
      // シーケンスは偶数（書いていない状態）から始める。
      anchor_sequence_(ring.header_->anchor_sequence.load(std::memory_order_relaxed) & ~1ULL) {}

void AudioFeedWriter::push_stereo(const audio_core::StreamBlockTiming& timing,
                                  std::span<const float> left,
                                  std::span<const float> right) noexcept VOCROZ_NONBLOCKING {
    if (timing.anchor && timing.anchor != last_anchor_) {
        publish_anchor(*timing.anchor);
    }
    detail::AudioFeedHeader& header = *ring_.header_;
    const std::uint64_t read_index = header.read_index.load(std::memory_order_acquire);
    // 読み手の位置が壊れていても（書き込み位置より先など）、差は符号なしで大きな値になり、
    // 満杯として扱われる。書き手は自分の位置の範囲のスロットにしか書かない。
    if (write_index_ - read_index >= kAudioFeedSlotCount) {
        header.dropped_blocks.store(header.dropped_blocks.load(std::memory_order_relaxed) + 1,
                                    std::memory_order_relaxed);
        return;
    }
    detail::AudioFeedSlot& slot = ring_.slots_[write_index_ % kAudioFeedSlotCount];
    const std::size_t frames =
        std::min({left.size(), right.size(), static_cast<std::size_t>(kAudioFeedFramesPerSlot)});
    std::copy_n(left.begin(), frames, slot.left.begin());
    std::copy_n(right.begin(), frames, slot.right.begin());
    slot.first_sample = timing.first_sample;
    slot.frames = static_cast<std::uint32_t>(frames);
    ++write_index_;
    // スロットを書き終えてから位置を進める。読み手は acquire で位置を読み、書き終えた中身を見る。
    header.write_index.store(write_index_, std::memory_order_release);
}

void AudioFeedWriter::publish_anchor(const audio_core::SampleClockAnchor& anchor) noexcept
    VOCROZ_NONBLOCKING {
    // シーケンスロック。書く前後でシーケンスを進め、読み手は前後のシーケンスが同じ偶数のときだけ
    // 値を使う。読み手を待たず、読み手にも書き手を待たせない。
    detail::AudioFeedHeader& header = *ring_.header_;
    header.anchor_sequence.store(anchor_sequence_ + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    header.anchor_sample.store(anchor.sample_position, std::memory_order_relaxed);
    header.anchor_counter.store(anchor.counter, std::memory_order_relaxed);
    anchor_sequence_ += 2;
    header.anchor_sequence.store(anchor_sequence_, std::memory_order_release);
    last_anchor_ = anchor;
}

}  // namespace vocroz::video
