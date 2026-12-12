// SPDX-License-Identifier: AGPL-3.0-only
//
// ClientMidiSender の実装。

#include "vocroz/session/client_midi_sender.h"

#include <chrono>
#include <span>
#include <utility>
#include <vector>

#include "vocroz/audio_core/midi_message.h"
#include "vocroz/transport/control_lane.h"

#include "wire/midi_message_codec.h"

namespace vocroz::session {
namespace {

// イベント 1 件のワイヤー上の最大の長さ（時刻 4 バイトとチャンネルメッセージ 3 バイト）。
constexpr std::size_t kMaxEventBytes = 4 + 3;

// 1 つのメッセージに入れるイベントの上限。種別の 1 バイトを除いた残りが、信頼制御層の 1 メッセージ
// の上限に収まる数にする。
constexpr std::size_t kMaxEventsPerMessage =
    (transport::kMaxControlMessageBytes - 1) / kMaxEventBytes;

// 子機の時計での時刻（マイクロ秒の下位 32 ビット）。親機は「受信時刻 − この時刻」の最小値で
// 自分の時計に写すので、時計の起点はどこでもよく、桁あふれで一周してよい（docs/adr/0029-midi-and-vsti.md）。
std::uint32_t sender_time_us(common::Clock::TimePoint timestamp) noexcept {
    const auto us =
        std::chrono::duration_cast<std::chrono::microseconds>(timestamp.time_since_epoch());
    return static_cast<std::uint32_t>(us.count());
}

std::span<const std::uint8_t> bytes_of(const audio_core::TimestampedMidiMessage& message) noexcept {
    return std::span<const std::uint8_t>(message.data.data(), message.size);
}

}  // namespace

ClientMidiSender::ClientMidiSender(HostLink& link, Wakeup wakeup)
    : link_(link), wakeup_(std::move(wakeup)) {}

ClientMidiSender::~ClientMidiSender() = default;

void ClientMidiSender::on_midi_message(const audio_core::TimestampedMidiMessage& message) noexcept {
    if (muted_.load(std::memory_order_acquire) || message.size == 0 || message.size > 3 ||
        !audio_core::is_channel_message(bytes_of(message))) {
        return;
    }
    if (!queue_.try_push(message)) {
        dropped_.fetch_add(1, std::memory_order_relaxed);
        if (audio_core::is_release_message(audio_core::make_midi_event(bytes_of(message)))) {
            // 止める側のメッセージを落とすと、親機でそのノートが鳴り続ける。全部止めるほうが害が
            // 小さい（AGENTS.md 1.2）。
            overflowed_.store(true, std::memory_order_release);
        }
    }
    if (wakeup_) {
        wakeup_();
    }
}

void ClientMidiSender::flush() {
    if (overflowed_.exchange(false, std::memory_order_acq_rel)) {
        // 落とした止める側のメッセージより後のものだけを送ると、止まらない音が残る。溜まったぶんも
        // 捨てて Panic にする。
        discard_queued();
        panic_pending_ = true;
    }
    if (panic_pending_ && !send_pending_panic()) {
        // Panic を送れないうちに後のイベントを送ると、Panic で止めるべき音の後に新しい音が混ざる。
        // 接続がない間のイベントは送れないので捨てる。
        discard_queued();
        return;
    }
    if (muted_.load(std::memory_order_acquire)) {
        discard_queued();
        return;
    }
    std::vector<wire::PeerMidiEvent> events;
    for (;;) {
        events.clear();
        while (events.size() < kMaxEventsPerMessage) {
            const auto message = queue_.try_pop();
            if (!message) {
                break;
            }
            wire::PeerMidiEvent event;
            event.sender_time_us = sender_time_us(message->timestamp);
            event.data = message->data;
            event.size = message->size;
            events.push_back(event);
        }
        if (events.empty()) {
            return;
        }
        if (!link_.send_midi(wire::encode_midi(events))) {
            // 接続がないか送信待ちが満杯。送れなかったイベントに Note Off
            // が含まれていたかもしれない ので、送った音があれば止めておく。
            dropped_.fetch_add(events.size(), std::memory_order_relaxed);
            discard_queued();
            release_sounding();
            return;
        }
        sounding_ = true;
    }
}

void ClientMidiSender::set_muted(bool muted) {
    const bool was_muted = muted_.exchange(muted, std::memory_order_acq_rel);
    if (muted && !was_muted) {
        // ミュートより前に弾いてまだ送っていない音は送らない。
        discard_queued();
        release_sounding();
    }
}

void ClientMidiSender::release() {
    discard_queued();
    release_sounding();
}

std::uint64_t ClientMidiSender::dropped_count() const noexcept {
    return dropped_.load(std::memory_order_relaxed);
}

void ClientMidiSender::discard_queued() {
    // 捨てる数をキューの容量で打ち切り、受信スレッドが積み続けても終わるようにする。
    for (std::size_t i = 0; i < kClientMidiQueueCapacity && queue_.try_pop(); ++i) {
    }
}

void ClientMidiSender::release_sounding() {
    if (sounding_) {
        panic_pending_ = true;
    }
    if (panic_pending_) {
        static_cast<void>(send_pending_panic());
    }
}

bool ClientMidiSender::send_pending_panic() {
    if (!link_.send_midi(wire::encode_midi_panic())) {
        return false;
    }
    panic_pending_ = false;
    sounding_ = false;
    return true;
}

}  // namespace vocroz::session
