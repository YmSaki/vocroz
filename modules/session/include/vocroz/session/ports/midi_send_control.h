// SPDX-License-Identifier: AGPL-3.0-only
//
// 子機で、親機へ送る MIDI の入力デバイスを開き、送信ミュートを反映するポート
// （docs/adr/0059-client-midi-send.md）。コンポジションルートが device の MIDI 入力と
// ClientMidiSender で実装する。選ぶ規則（保存、抜去、挿し直し）は ClientSession が持つ。
#pragma once

#include <string>
#include <vector>

#include "vocroz/control_protocol/entities.h"

namespace vocroz::session {

/// 子機の MIDI の入力と送信の操作。開いている MIDI 入力デバイスは同時に 1 つだけ。
/// スレッド安全性: コントロールスレッドから呼ぶ。実装はブロックしない。
class MidiSendControl {
public:
    virtual ~MidiSendControl() = default;

    /// 今使える MIDI 入力デバイスを列挙する。
    /// @return デバイスの一覧。取得できなければ空
    [[nodiscard]] virtual std::vector<control_protocol::MidiDevice> list_midi_inputs() = 0;

    /// 指定したデバイスを開き、届いた MIDI を送り口へ渡し始める。開いているデバイスがあれば
    /// 先に閉じる（閉じるときの Panic は close_midi_input() と同じ）。
    /// @param device_id デバイスの永続 ID（MidiDevice::id）
    /// @return 開けたら true
    /// エラー時の振る舞い: 別のデバイスへフォールバックしない。何も開かないまま false を返す。
    [[nodiscard]] virtual bool open_midi_input(const std::string& device_id) = 0;

    /// 開いているデバイスを閉じる。そのデバイスで送った音が親機で鳴り続けないよう、親機に Panic を
    /// 送る。開いていなければ何もしない。
    virtual void close_midi_input() = 0;

    /// 送信ミュートを反映する。ミュート中は MIDI を送らない。ミュートにしたときは、解除中に送った
    /// 音が親機で鳴り続けないよう、親機に Panic を送る。
    /// @param muted ミュートするなら true
    virtual void set_midi_send_muted(bool muted) = 0;
};

}  // namespace vocroz::session
