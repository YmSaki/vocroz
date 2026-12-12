// SPDX-License-Identifier: AGPL-3.0-only
//
// MIDI 入力デバイスの一覧を整える関数の実装。

#include "detail/midi_device_utils.h"

#include <utility>

#include "vocroz/control_protocol/constants.h"

namespace vocroz::session::detail {

std::vector<control_protocol::MidiDevice> limit_midi_devices(
    std::vector<control_protocol::MidiDevice> devices) {
    namespace cp = control_protocol;
    std::erase_if(devices, [](const cp::MidiDevice& device) {
        return device.id.empty() || device.id.size() > cp::kMaxMidiDeviceIdBytes ||
               device.name.size() > cp::kMaxTextBytes;
    });
    if (devices.size() > cp::kMaxMidiDevices) {
        devices.resize(cp::kMaxMidiDevices);
    }
    return devices;
}

}  // namespace vocroz::session::detail
