// SPDX-License-Identifier: AGPL-3.0-only
//
// UI に送る MIDI 入力デバイスの一覧を、1 メッセージに収まる形に整える。親機（SessionInfo の
// midi_devices）と子機（ClientSnapshot の midi_inputs）で同じ規則を使う
// （docs/adr/0056-instrument-and-midi-routing.md）。
#pragma once

#include <vector>

#include "vocroz/control_protocol/entities.h"

namespace vocroz::session::detail {

/// UI のデコーダーが受け付けない ID や名前のデバイスを除き、kMaxMidiDevices 件までに切り詰める。
/// 載せると、そのスナップショットごと UI に捨てられるため。除いたデバイスは選べない。
/// @param devices 列挙したデバイス（列挙の順）
/// @return 整えた一覧（順は変えない）
[[nodiscard]] std::vector<control_protocol::MidiDevice> limit_midi_devices(
    std::vector<control_protocol::MidiDevice> devices);

}  // namespace vocroz::session::detail
