// SPDX-License-Identifier: AGPL-3.0-only
//
// 子機の MIDI の送り口。子機で選んだ MIDI 入力デバイスから届いたメッセージを、信頼制御層の MIDI
// レーンで親機へ送る（docs/adr/0029-midi-and-vsti.md、docs/adr/0059-client-midi-send.md）。
// PeerMidiInbox（親機の受け口）と対になる。
//
// 打鍵から送信までの経路: MIDI の受信スレッドが SPSC キューに積み、コントロールスレッドを起こす
// （wakeup）。コントロールスレッドは flush() で溜まったぶんをまとめてエンコードし、HostLink の
// MIDI
// レーンで送る。信頼制御層はコントロールスレッドにしかないので、受信スレッドから直接は送らない。
// 起こすのを待たずに周期の処理（poll）を待つと、その周期（10ms）だけ遅れるため。
//
// 音残りを防ぐ規則:
// - 送信ミュート中は送らない（初期ミュート）。ミュートにしたとき、解除中に送った音があれば
//   親機に Panic を送る。Panic は MIDI イベントと同じレーンで送るので、先に送った Note On より後に
//   必ず処理される
// - MIDI 入力デバイスを閉じたとき（選び直し、抜去）も Panic を送る
// - キューがあふれて止める側のメッセージ（Note Off、ペダルのオフなど）を落としたとき、送れなかった
//   メッセージがあるときも Panic を送る（フェイルセーフ、AGENTS.md 1.2）
// - Panic を送れなかったら（接続がない）、次の flush() で送り直す。接続が切れたときは親機が自分で
//   Panic にするので、送り直しは念のための重ね掛けになる
//
// スレッド安全性: on_midi_message() は MIDI の受信スレッド（同時に 1 つ）だけ、それ以外は
// コントロールスレッドから呼ぶ。
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>

#include "vocroz/audio_core/midi_input_queue.h"
#include "vocroz/audio_core/ports/midi_input_callback.h"
#include "vocroz/common/spsc_queue.h"
#include "vocroz/session/ports/host_link.h"

namespace vocroz::session {

/// 子機で、MIDI の受信スレッドからコントロールスレッドへ渡す MIDI メッセージの数の上限。
/// コントロールスレッドはメッセージが届くたびに起こされて取り出すので、通常は数件しか溜まらない。
/// コントロールスレッドが UI の処理で数百 ms 止まっても、コントローラーの連続送信（毎秒数百件）で
/// あふれない大きさにする（親機の MidiInputQueue と同じ。2 のべき乗は SpscQueue の制約）。
inline constexpr std::size_t kClientMidiQueueCapacity = 1024;

/// 子機の MIDI の送り口。
class ClientMidiSender final : public audio_core::MidiInputCallback {
public:
    /// コントロールスレッドを起こし、早めに flush() を呼ばせる関数。MIDI の受信スレッドから呼ぶ。
    /// ブロックせず、何度呼んでもよい（まとめて 1 回の flush() でよい）。
    using Wakeup = std::function<void()>;

    /// @param link   MIDI レーンの送り先。このオブジェクトより長く生存させる
    /// @param wakeup コントロールスレッドを起こす関数。空なら起こさず、周期の flush() を待つ
    ClientMidiSender(HostLink& link, Wakeup wakeup);
    ~ClientMidiSender() override;

    ClientMidiSender(const ClientMidiSender&) = delete;
    ClientMidiSender& operator=(const ClientMidiSender&) = delete;
    ClientMidiSender(ClientMidiSender&&) = delete;
    ClientMidiSender& operator=(ClientMidiSender&&) = delete;

    /// MIDI 入力デバイスから届いたメッセージを積み、コントロールスレッドを起こす。送信ミュート中は
    /// 積まない。
    /// スレッド安全性: MIDI の受信スレッド（同時に 1 つ）から呼ぶ。ヒープを確保せず、ブロックしない
    /// （wakeup の実装もブロックしないこと）。
    void on_midi_message(const audio_core::TimestampedMidiMessage& message) noexcept override;

    /// 溜まったメッセージをエンコードして送る。送れなかった Panic があれば先に送る。
    /// wakeup で起こされたときと、コントロールスレッドの周期の処理で呼ぶ。
    /// スレッド安全性: コントロールスレッドから呼ぶ。
    void flush();

    /// 送信ミュートを反映する。ミュートにしたときは、溜まったメッセージを捨て、解除中に送った音が
    /// あれば Panic を送る。起動時はミュート。
    /// @param muted ミュートするなら true
    /// スレッド安全性: コントロールスレッドから呼ぶ。
    void set_muted(bool muted);

    /// MIDI 入力デバイスを閉じた（選び直し、抜去）。溜まったメッセージを捨て、送った音があれば
    /// Panic を送る。
    /// スレッド安全性: コントロールスレッドから呼ぶ。入力デバイスを止めてから呼ぶ。
    void release();

    /// 落としたメッセージの累計（キューのあふれと、送れなかったぶん）。診断に使う。
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] std::uint64_t dropped_count() const noexcept;

private:
    // 溜まったメッセージを捨てる。
    void discard_queued();
    // 送った音があれば Panic を送る（送れなければ送り直しを予約する）。
    void release_sounding();
    // 予約した Panic を送る。送れたら true。
    bool send_pending_panic();

    HostLink& link_;
    Wakeup wakeup_;
    common::SpscQueue<audio_core::TimestampedMidiMessage, kClientMidiQueueCapacity> queue_;
    std::atomic<bool> muted_{true};
    // キューがあふれて、止める側のメッセージを落とした。
    std::atomic<bool> overflowed_{false};
    std::atomic<std::uint64_t> dropped_{0};
    // 前の Panic の後に MIDI を送った（親機で鳴っている音があるかもしれない）。
    bool sounding_ = false;
    // 送れなかった Panic がある。
    bool panic_pending_ = false;
};

}  // namespace vocroz::session
