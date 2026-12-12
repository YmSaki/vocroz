// SPDX-License-Identifier: AGPL-3.0-only
//
// IsolatedBlockServer の実装。

#include "vocroz/plugin_host/isolated_block_server.h"

#include <algorithm>
#include <span>

#include "wire/isolated_block_layout.h"

namespace vocroz::plugin_host {

IsolatedBlockServer::IsolatedBlockServer(IsolatedBlockChannel channel,
                                         audio_core::PluginProcessor& plugin) noexcept
    : channel_(channel), plugin_(plugin), layout_(plugin.layout()) {
    layout_.input_channels = std::min(layout_.input_channels, kIsolatedMaxChannels);
    layout_.output_channels = std::min(layout_.output_channels, kIsolatedMaxChannels);
    for (std::size_t c = 0; c < kIsolatedMaxChannels; ++c) {
        channels_[c] = channel_.slot_->audio[c];
    }
    // つないだ時点までの依頼は処理しない。前のホストが残した依頼を、別のプラグインで処理しないため。
    served_seq_ = channel_.header_->request_seq.load(std::memory_order_acquire);
    channel_.header_->response_seq.store(served_seq_, std::memory_order_release);
}

bool IsolatedBlockServer::serve_pending() noexcept VOCROZ_NONBLOCKING {
    wire::IsolatedBlockHeader& header = *channel_.header_;
    const std::uint64_t seq = header.request_seq.load(std::memory_order_acquire);
    if (seq == served_seq_) {
        return false;
    }
    wire::IsolatedBlockSlot& slot = *channel_.slot_;
    const std::size_t frames = slot.frames;
    const std::size_t midi_count = slot.midi_count;
    bool ok = !failed_ && frames > 0 && frames <= kIsolatedMaxFrames &&
              midi_count <= kIsolatedMaxMidiEvents;
    if (ok) {
        // MIDI の位置は、ブロックの外を指していればブロックの末尾に寄せる。プラグインの実装に、
        // 範囲の外の位置を渡さないため。
        for (std::size_t i = 0; i < midi_count; ++i) {
            slot.midi[i].sample_offset = std::min<std::uint32_t>(
                slot.midi[i].sample_offset, static_cast<std::uint32_t>(frames - 1));
        }
        const std::size_t used = std::max(layout_.input_channels, layout_.output_channels);
        for (std::size_t c = layout_.input_channels; c < used; ++c) {
            std::fill_n(slot.audio[c], frames, 0.0F);
        }
        audio_core::PluginProcessContext context;
        context.channels = std::span<float* const>(channels_.data(), used);
        context.frames = frames;
        context.midi = std::span<const audio_core::MidiEvent>(slot.midi, midi_count);
        ok = plugin_.process(context) == audio_core::PluginProcessStatus::kOk;
    }
    // 一度失敗したら、以降も失敗を返す。pa-engine は最初の失敗でノードを無音にするが、念のため
    // 失敗したプラグインを再び呼ばない。
    failed_ = !ok;
    header.response_status.store(ok ? wire::kResponseOk : wire::kResponseFailed,
                                 std::memory_order_relaxed);
    header.response_seq.store(seq, std::memory_order_release);
    served_seq_ = seq;
    return true;
}

void IsolatedBlockServer::run(BlockSignal& signal, const std::atomic<bool>& stop,
                              std::chrono::milliseconds poll) noexcept {
    while (!stop.load(std::memory_order_acquire)) {
        (void)signal.wait_for(poll);
        (void)serve_pending();
    }
}

}  // namespace vocroz::plugin_host
