// SPDX-License-Identifier: AGPL-3.0-only
//
// IsolatedPluginProcessor の実装。

#include "vocroz/plugin_host/isolated_plugin_processor.h"

#include <algorithm>
#include <utility>

#include "vocroz/plugin_host/constants.h"

#include "detail/midi_budget.h"
#include "plugin_host_constants.h"
#include "wire/isolated_block_layout.h"

namespace vocroz::plugin_host {
namespace {

static_assert(kIsolatedMaxMidiEvents == kMaxMidiEventsPerProcess,
              "実行モードで、1 回の処理に渡す MIDI の件数を変えない");
static_assert(kIsolationDelaySamples >= kIsolatedMaxFrames,
              "1 ブロックの遅れは、1 回に処理する最大のサンプル数以上でなければ FIFO が空になる");

// FIFO の容量。溜まるのは遅れの分と、1 回の処理の分まで。
constexpr std::size_t kFifoCapacity = kIsolationDelaySamples + kIsolatedMaxFrames;

// この点数に達したら、ホストが間に合わないとして失敗にする。
constexpr std::size_t kLateScoreLimit = kIsolatedLatePenalty * kIsolatedMaxConsecutiveLateBlocks;

void silence(const audio_core::PluginProcessContext& context,
             std::size_t frames) noexcept VOCROZ_NONBLOCKING {
    for (float* channel : context.channels) {
        std::fill_n(channel, frames, 0.0F);
    }
}

// 失敗の理由を、グラフに返す処理の結果にする。グラフは区分を失敗の印に残し、session が
// オペレーターに理由を知らせる（docs/adr/0063-plugin-out-of-process.md）。
audio_core::PluginProcessStatus status_of(IsolationFault fault) noexcept VOCROZ_NONBLOCKING {
    switch (fault) {
        case IsolationFault::kNone:
            return audio_core::PluginProcessStatus::kOk;
        case IsolationFault::kPluginFailed:
            return audio_core::PluginProcessStatus::kFailed;
        case IsolationFault::kHostLost:
            return audio_core::PluginProcessStatus::kHostLost;
        case IsolationFault::kDeadlineMissed:
            return audio_core::PluginProcessStatus::kNotResponding;
    }
    return audio_core::PluginProcessStatus::kFailed;
}

}  // namespace

common::Result<std::shared_ptr<IsolatedPluginProcessor>, IsolatedBlockError>
IsolatedPluginProcessor::create(std::unique_ptr<SharedBlockMemory> memory,
                                std::unique_ptr<BlockSignal> request_signal, Config config) {
    auto channel = IsolatedBlockChannel::attach(memory->bytes());
    if (!channel) {
        return common::make_unexpected(channel.error());
    }
    config.layout.input_channels = std::min(config.layout.input_channels, kIsolatedMaxChannels);
    config.layout.output_channels = std::min(config.layout.output_channels, kIsolatedMaxChannels);
    return std::shared_ptr<IsolatedPluginProcessor>(new IsolatedPluginProcessor(
        std::move(memory), std::move(request_signal), channel.value(), config));
}

IsolatedPluginProcessor::IsolatedPluginProcessor(std::unique_ptr<SharedBlockMemory> memory,
                                                 std::unique_ptr<BlockSignal> request_signal,
                                                 IsolatedBlockChannel channel, Config config)
    : memory_(std::move(memory)),
      request_signal_(std::move(request_signal)),
      channel_(channel),
      config_(config),
      pending_midi_(kIsolatedMaxMidiEvents) {
    for (auto& fifo : fifo_) {
        fifo.assign(kFifoCapacity, 0.0F);
    }
    // 依頼の番号は共有メモリに残っている値から続ける。同じ受け渡し口を使い直しても、ホストが
    // 古い番号の依頼を新しい依頼と取り違えないため。
    sent_seq_ = channel_.header_->request_seq.load(std::memory_order_relaxed);
    reset_fifo();
}

IsolatedPluginProcessor::~IsolatedPluginProcessor() = default;

audio_core::PluginBusLayout IsolatedPluginProcessor::layout() const noexcept {
    return config_.layout;
}

std::size_t IsolatedPluginProcessor::latency_samples() const noexcept {
    return config_.plugin_latency_samples + kIsolationDelaySamples;
}

audio_core::PluginProcessStatus IsolatedPluginProcessor::process(
    const audio_core::PluginProcessContext& context) noexcept VOCROZ_NONBLOCKING {
    if (const IsolationFault fault = fault_.load(std::memory_order_relaxed);
        fault != IsolationFault::kNone) {
        return status_of(fault);
    }
    if (host_lost_.load(std::memory_order_acquire)) {
        return fail(IsolationFault::kHostLost);
    }
    const std::size_t frames = std::min(context.frames, kIsolatedMaxFrames);
    if (frames == 0) {
        return audio_core::PluginProcessStatus::kOk;
    }
    wire::IsolatedBlockHeader& header = *channel_.header_;
    if (in_flight_) {
        if (header.response_seq.load(std::memory_order_acquire) != sent_seq_) {
            return on_late(context, frames);
        }
        in_flight_ = false;
        if (header.response_status.load(std::memory_order_relaxed) != wire::kResponseOk) {
            return fail(IsolationFault::kPluginFailed);
        }
        late_score_ = late_score_ > 0 ? late_score_ - 1 : 0;
        // 間に合わなかった後に届いた結果は捨てる。FIFO を作り直して、遅れを 1 ブロックに戻すため。
        if (!resync_) {
            push_output(in_flight_frames_);
        }
    }
    if (resync_) {
        reset_fifo();
        resync_ = false;
    }
    submit(context, frames);
    pop_output(context, frames);
    return audio_core::PluginProcessStatus::kOk;
}

void IsolatedPluginProcessor::mark_host_lost() noexcept {
    host_lost_.store(true, std::memory_order_release);
}

IsolationFault IsolatedPluginProcessor::fault() const noexcept {
    return fault_.load(std::memory_order_acquire);
}

std::uint64_t IsolatedPluginProcessor::late_blocks() const noexcept {
    return late_blocks_.load(std::memory_order_relaxed);
}

audio_core::PluginProcessStatus IsolatedPluginProcessor::fail(IsolationFault cause) noexcept
    VOCROZ_NONBLOCKING {
    IsolationFault expected = IsolationFault::kNone;
    // 最初の理由を残す。続けて起きた別の理由（落ちたホストが間に合わないなど）で上書きしない。
    if (fault_.compare_exchange_strong(expected, cause, std::memory_order_release,
                                       std::memory_order_relaxed)) {
        return status_of(cause);
    }
    return status_of(expected);
}

audio_core::PluginProcessStatus IsolatedPluginProcessor::on_late(
    const audio_core::PluginProcessContext& context,
    std::size_t frames) noexcept VOCROZ_NONBLOCKING {
    late_blocks_.fetch_add(1, std::memory_order_relaxed);
    late_score_ += kIsolatedLatePenalty;
    if (late_score_ >= kLateScoreLimit) {
        return fail(IsolationFault::kDeadlineMissed);
    }
    // スロットはまだホストが使っているので、このブロックの音声は依頼できない。MIDI だけは次の依頼の
    // 先頭に持ち越す（Note Off を落とすと音残りになるため）。位置は次のブロックの先頭にする。
    detail::MidiBudget budget(kIsolatedMaxMidiEvents,
                              std::span(pending_midi_.data(), pending_midi_count_), context.midi);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < pending_midi_count_; ++i) {
        if (budget.admit(pending_midi_[i])) {
            pending_midi_[kept++] = pending_midi_[i];
        }
    }
    for (const audio_core::MidiEvent& event : context.midi) {
        if (budget.admit(event)) {
            audio_core::MidiEvent carried = event;
            carried.sample_offset = 0;
            pending_midi_[kept++] = carried;
        }
    }
    pending_midi_count_ = kept;
    resync_ = true;
    silence(context, frames);
    return audio_core::PluginProcessStatus::kOk;
}

void IsolatedPluginProcessor::submit(const audio_core::PluginProcessContext& context,
                                     std::size_t frames) noexcept VOCROZ_NONBLOCKING {
    wire::IsolatedBlockSlot& slot = *channel_.slot_;
    slot.frames = static_cast<std::uint32_t>(frames);
    const std::size_t inputs = std::min(config_.layout.input_channels, context.channels.size());
    for (std::size_t c = 0; c < inputs; ++c) {
        std::copy_n(context.channels[c], frames, slot.audio[c]);
    }
    detail::MidiBudget budget(kIsolatedMaxMidiEvents,
                              std::span(pending_midi_.data(), pending_midi_count_), context.midi);
    std::size_t count = 0;
    for (std::size_t i = 0; i < pending_midi_count_; ++i) {
        if (budget.admit(pending_midi_[i])) {
            slot.midi[count++] = pending_midi_[i];
        }
    }
    const auto last_offset = static_cast<std::uint32_t>(frames - 1);
    for (const audio_core::MidiEvent& event : context.midi) {
        if (budget.admit(event)) {
            audio_core::MidiEvent copied = event;
            copied.sample_offset = std::min(copied.sample_offset, last_offset);
            slot.midi[count++] = copied;
        }
    }
    pending_midi_count_ = 0;
    slot.midi_count = static_cast<std::uint32_t>(count);

    ++sent_seq_;
    in_flight_ = true;
    in_flight_frames_ = frames;
    channel_.header_->request_seq.store(sent_seq_, std::memory_order_release);
    request_signal_->notify();
}

void IsolatedPluginProcessor::reset_fifo() noexcept VOCROZ_NONBLOCKING {
    for (auto& fifo : fifo_) {
        std::fill(fifo.begin(), fifo.end(), 0.0F);
    }
    fifo_read_ = 0;
    fifo_level_ = kIsolationDelaySamples;
}

void IsolatedPluginProcessor::push_output(std::size_t frames) noexcept VOCROZ_NONBLOCKING {
    const wire::IsolatedBlockSlot& slot = *channel_.slot_;
    const std::size_t count = std::min(frames, kFifoCapacity - fifo_level_);
    const std::size_t outputs = config_.layout.output_channels;
    for (std::size_t c = 0; c < outputs; ++c) {
        std::size_t write = (fifo_read_ + fifo_level_) % kFifoCapacity;
        for (std::size_t i = 0; i < count; ++i) {
            fifo_[c][write] = slot.audio[c][i];
            write = write + 1 == kFifoCapacity ? 0 : write + 1;
        }
    }
    fifo_level_ += count;
}

void IsolatedPluginProcessor::pop_output(const audio_core::PluginProcessContext& context,
                                         std::size_t frames) noexcept VOCROZ_NONBLOCKING {
    const std::size_t count = std::min(frames, fifo_level_);
    const std::size_t outputs = std::min(config_.layout.output_channels, context.channels.size());
    for (std::size_t c = 0; c < outputs; ++c) {
        float* out = context.channels[c];
        std::size_t read = fifo_read_;
        for (std::size_t i = 0; i < count; ++i) {
            out[i] = fifo_[c][read];
            read = read + 1 == kFifoCapacity ? 0 : read + 1;
        }
        std::fill(out + count, out + frames, 0.0F);
    }
    fifo_read_ = (fifo_read_ + count) % kFifoCapacity;
    fifo_level_ -= count;
}

}  // namespace vocroz::plugin_host
