// SPDX-License-Identifier: AGPL-3.0-only
//
// IsolatedBlockChannel の作成と接続。

#include "vocroz/plugin_host/isolated_block_channel.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <new>

#include "wire/isolated_block_layout.h"

namespace vocroz::plugin_host {
namespace {

using common::make_unexpected;
using wire::IsolatedBlockHeader;
using wire::IsolatedBlockSlot;

[[nodiscard]] bool is_aligned(const std::byte* data) noexcept {
    return reinterpret_cast<std::uintptr_t>(data) % wire::kCacheLine == 0;
}

}  // namespace

std::size_t IsolatedBlockChannel::required_bytes() noexcept {
    return wire::kSlotOffset + sizeof(IsolatedBlockSlot);
}

common::Result<IsolatedBlockChannel, IsolatedBlockError> IsolatedBlockChannel::create(
    std::span<std::byte> memory) noexcept {
    if (memory.size() < required_bytes()) {
        return make_unexpected(IsolatedBlockError::kTooSmall);
    }
    if (!is_aligned(memory.data())) {
        return make_unexpected(IsolatedBlockError::kMisaligned);
    }
    // 範囲全体に書き込んで、OS にページを割り当てさせる。オーディオスレッドが初めて書くときに
    // ページフォールトの処理を待たないため。
    std::fill(memory.begin(), memory.end(), std::byte{0});

    auto* header = new (memory.data()) IsolatedBlockHeader{};
    auto* slot = new (memory.data() + wire::kSlotOffset) IsolatedBlockSlot{};
    header->layout_version = kIsolatedLayoutVersion;
    header->sample_rate = static_cast<std::uint32_t>(audio_core::kSampleRate);
    header->max_frames = static_cast<std::uint32_t>(kIsolatedMaxFrames);
    header->max_channels = static_cast<std::uint32_t>(kIsolatedMaxChannels);
    header->max_midi_events = static_cast<std::uint32_t>(kIsolatedMaxMidiEvents);
    // 印は最後に書く。ほかのフィールドを書き終える前の状態に、ホストがつながないため。
    std::atomic_thread_fence(std::memory_order_release);
    header->magic = wire::kIsolatedBlockMagic;
    return IsolatedBlockChannel{header, slot};
}

common::Result<IsolatedBlockChannel, IsolatedBlockError> IsolatedBlockChannel::attach(
    std::span<std::byte> memory) noexcept {
    if (memory.size() < required_bytes()) {
        return make_unexpected(IsolatedBlockError::kTooSmall);
    }
    if (!is_aligned(memory.data())) {
        return make_unexpected(IsolatedBlockError::kMisaligned);
    }
    auto* header = std::launder(reinterpret_cast<IsolatedBlockHeader*>(memory.data()));
    // 印から確かめる。作る途中のメモリなら、ほかの値はまだ意味を持たない。
    if (header->magic != wire::kIsolatedBlockMagic) {
        return make_unexpected(IsolatedBlockError::kIncompatible);
    }
    std::atomic_thread_fence(std::memory_order_acquire);
    if (header->layout_version != kIsolatedLayoutVersion ||
        header->sample_rate != audio_core::kSampleRate ||
        header->max_frames != kIsolatedMaxFrames || header->max_channels != kIsolatedMaxChannels ||
        header->max_midi_events != kIsolatedMaxMidiEvents) {
        return make_unexpected(IsolatedBlockError::kIncompatible);
    }
    auto* slot =
        std::launder(reinterpret_cast<IsolatedBlockSlot*>(memory.data() + wire::kSlotOffset));
    return IsolatedBlockChannel{header, slot};
}

}  // namespace vocroz::plugin_host
