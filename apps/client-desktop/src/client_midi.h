// SPDX-License-Identifier: AGPL-3.0-only
//
// 子機の MIDI の入力（session の MidiSendControl の実装）。選んだ MIDI 入力ポートを 1 つだけ開き、
// 届いたメッセージを ClientMidiSender へ渡す（docs/adr/0059-client-midi-send.md）。
// どの機器を開くか、抜去と挿し直しをどう扱うかは ClientSession が決め、ここはポートの開閉と、
// 閉じるときに ClientMidiSender に Panic を送らせることだけを受け持つ。
//
// ポートの一覧と開閉は JUCE のメッセージスレッドでしか扱えない。子機モードのコントロールスレッドは
// JUCE のメッセージスレッドなので、ここもコントロールスレッドで使う。届いたメッセージは JUCE の
// 受信スレッドから直接 ClientMidiSender のキューへ積み、コントロールスレッドの周期を待たない。
#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "vocroz/audio_core/ports/audio_device_listener.h"
#include "vocroz/audio_core/ports/midi_device_catalog.h"
#include "vocroz/audio_core/ports/midi_input.h"
#include "vocroz/common/ports/logger.h"
#include "vocroz/session/client_midi_sender.h"
#include "vocroz/session/ports/midi_send_control.h"

namespace vocroz::client {

/// MIDI 入力ポートを ID から作る関数。作るだけで開かない（開くのは MidiInput::start()）。
/// コンポジションルートが device の make_juce_midi_input() で実装する。
using MidiInputOpener = std::function<std::unique_ptr<audio_core::MidiInput>(const std::string&)>;

/// 子機の MIDI の入力。
/// スレッド安全性: take_device_lost() 以外はコントロールスレッド（JUCE のメッセージスレッド）から
/// 呼ぶ。
class ClientMidi final : public session::MidiSendControl, private audio_core::AudioDeviceListener {
public:
    /// 注入する依存。どれもこのオブジェクトより長く生存させる（AGENTS.md 4.3）。
    struct Ports {
        audio_core::MidiDeviceCatalog& catalog;  ///< 使える MIDI 入力ポートの一覧
        MidiInputOpener open;                    ///< ポートの作り方
        session::ClientMidiSender& sender;       ///< 届いた MIDI の送り口
        common::Logger& logger;
    };

    /// @param ports 注入する依存
    explicit ClientMidi(Ports ports);
    /// 開いているポートを閉じる。
    ~ClientMidi() override;
    ClientMidi(const ClientMidi&) = delete;
    ClientMidi& operator=(const ClientMidi&) = delete;

    // --- session::MidiSendControl ---
    [[nodiscard]] std::vector<control_protocol::MidiDevice> list_midi_inputs() override;
    [[nodiscard]] bool open_midi_input(const std::string& device_id) override;
    void close_midi_input() override;
    void set_midi_send_muted(bool muted) override;

    /// 開いているポートが抜去されたかを返し、印を消す。コントロールスレッドの周期の処理で見て、
    /// ClientSession::on_midi_input_lost() に渡す。
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] bool take_device_lost() noexcept;

private:
    // audio_core::AudioDeviceListener
    void on_device_lost() noexcept override;

    // ポートを止めて破棄する。破棄の後にはコールバックが呼ばれない。
    void stop_input();

    Ports ports_;
    std::unique_ptr<audio_core::MidiInput> input_;
    std::atomic<bool> lost_{false};
};

}  // namespace vocroz::client
