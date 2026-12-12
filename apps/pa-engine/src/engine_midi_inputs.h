// SPDX-License-Identifier: AGPL-3.0-only
//
// session の MidiInputControl ポートを pa-engine の MIDI の入力につなぐ
// （docs/adr/0056-instrument-and-midi-routing.md）。
//
// MIDI デバイスの開閉は JUCE のメッセージスレッドでしかできないので、開くデバイスの選択は
// コンポジションルートが渡す関数でメッセージスレッドへ移す。Panic はキューへ直接求める
// （request_panic() はどのスレッドからも呼べ、メッセージスレッドを待たずに済む）。
#pragma once

#include <functional>
#include <set>
#include <string>
#include <vector>

#include "vocroz/session/peer_midi_inbox.h"
#include "vocroz/session/ports/midi_input_control.h"

#include "device_midi_relay.h"

namespace vocroz::engine {

/// MIDI の入力の操作の実装。
/// スレッド安全性: コントロールスレッドから呼ぶ。
class EngineMidiInputs final : public session::MidiInputControl {
public:
    /// 開くデバイスの選択を、デバイスを開閉するスレッドへ渡す関数。ブロックしない。
    using DeviceSelector = std::function<void(std::set<std::string, std::less<>>)>;

    /// 注入する依存。どれもこのオブジェクトより長く生存させる（AGENTS.md 4.3）。
    struct Ports {
        DeviceMidiRelay& devices;       ///< MIDI デバイスのキュー（Panic の宛先）
        session::PeerMidiInbox& peers;  ///< 子機の MIDI のキュー（Panic の宛先）
        DeviceSelector select_devices;  ///< 開くデバイスの選択の渡し先
    };

    /// @param ports 注入する依存
    explicit EngineMidiInputs(Ports ports) : ports_(std::move(ports)) {}

    void use_devices(std::vector<std::string> device_ids) override;
    void panic_all() override;

private:
    Ports ports_;
};

}  // namespace vocroz::engine
