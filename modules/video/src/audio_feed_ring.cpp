// SPDX-License-Identifier: AGPL-3.0-only
//
// AudioFeedRing の作成と接続。

#include "vocroz/video/audio_feed_ring.h"

#include <algorithm>
#include <cstdint>
#include <new>

#include "detail/audio_feed_layout.h"

namespace vocroz::video {
namespace {

using common::make_unexpected;
using detail::AudioFeedHeader;
using detail::AudioFeedSlot;

[[nodiscard]] bool is_aligned(const std::byte* data) noexcept {
    return reinterpret_cast<std::uintptr_t>(data) % detail::kCacheLine == 0;
}

}  // namespace

std::size_t AudioFeedRing::required_bytes() noexcept {
    return detail::kSlotsOffset + kAudioFeedSlotCount * sizeof(AudioFeedSlot);
}

common::Result<AudioFeedRing, AudioFeedError> AudioFeedRing::create(
    std::span<std::byte> memory) noexcept {
    if (memory.size() < required_bytes()) {
        return make_unexpected(AudioFeedError::kTooSmall);
    }
    if (!is_aligned(memory.data())) {
        return make_unexpected(AudioFeedError::kMisaligned);
    }
    // 範囲全体に書き込んで、OS にページを割り当てさせる。オーディオスレッドが初めて書くときに
    // ページフォールトの処理（ゼロのページの割り当て）を待たないため。
    std::fill(memory.begin(), memory.end(), std::byte{0});

    auto* header = new (memory.data()) AudioFeedHeader{};
    auto* slots = reinterpret_cast<AudioFeedSlot*>(memory.data() + detail::kSlotsOffset);
    for (std::size_t i = 0; i < kAudioFeedSlotCount; ++i) {
        new (slots + i) AudioFeedSlot{};
    }
    header->layout_version = kAudioFeedLayoutVersion;
    header->slot_count = static_cast<std::uint32_t>(kAudioFeedSlotCount);
    header->frames_per_slot = static_cast<std::uint32_t>(kAudioFeedFramesPerSlot);
    header->channels = static_cast<std::uint32_t>(kAudioFeedChannels);
    header->sample_rate = static_cast<std::uint32_t>(audio_core::kSampleRate);
    // 印は最後に書く。ほかのフィールドを書き終える前の状態に、読み手がつながないため。
    std::atomic_thread_fence(std::memory_order_release);
    header->magic = detail::kAudioFeedMagic;
    return AudioFeedRing{header, slots};
}

common::Result<AudioFeedRing, AudioFeedError> AudioFeedRing::attach(
    std::span<std::byte> memory) noexcept {
    if (memory.size() < required_bytes()) {
        return make_unexpected(AudioFeedError::kTooSmall);
    }
    if (!is_aligned(memory.data())) {
        return make_unexpected(AudioFeedError::kMisaligned);
    }
    auto* header = std::launder(reinterpret_cast<AudioFeedHeader*>(memory.data()));
    // 印から確かめる。作る途中のメモリなら、ほかの値はまだ意味を持たない。
    if (header->magic != detail::kAudioFeedMagic) {
        return make_unexpected(AudioFeedError::kIncompatible);
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    if (header->layout_version != kAudioFeedLayoutVersion ||
        header->slot_count != kAudioFeedSlotCount ||
        header->frames_per_slot != kAudioFeedFramesPerSlot ||
        header->channels != kAudioFeedChannels || header->sample_rate != audio_core::kSampleRate) {
        return make_unexpected(AudioFeedError::kIncompatible);
    }
    auto* slots =
        std::launder(reinterpret_cast<AudioFeedSlot*>(memory.data() + detail::kSlotsOffset));
    return AudioFeedRing{header, slots};
}

std::uint64_t AudioFeedRing::dropped_blocks() const noexcept {
    return header_->dropped_blocks.load(std::memory_order_relaxed);
}

}  // namespace vocroz::video
