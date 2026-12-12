// SPDX-License-Identifier: AGPL-3.0-only
//
// engine_midi_inputs.h の実装。

#include "engine_midi_inputs.h"

#include <utility>

namespace vocroz::engine {

void EngineMidiInputs::use_devices(std::vector<std::string> device_ids) {
    if (!ports_.select_devices) {
        return;
    }
    std::set<std::string, std::less<>> wanted;
    for (auto& id : device_ids) {
        wanted.insert(std::move(id));
    }
    ports_.select_devices(std::move(wanted));
}

void EngineMidiInputs::panic_all() {
    ports_.devices.panic_all();
    ports_.peers.panic_all();
}

}  // namespace vocroz::engine
