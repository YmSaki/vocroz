// SPDX-License-Identifier: AGPL-3.0-only
//
// UI に送る MIDI 入力デバイスの一覧を整える関数の単体テスト。

#include "detail/midi_device_utils.h"

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/control_protocol/constants.h"

namespace vocroz::session::detail {
namespace {

namespace cp = control_protocol;

TEST(MidiDeviceUtilsTest, DropsDevicesTheUiCannotDecodeAndKeepsOrder) {
    const std::vector<cp::MidiDevice> listed{
        {"a", "Keys"},
        {"", "No id"},
        {std::string(cp::kMaxMidiDeviceIdBytes + 1, 'x'), "Long id"},
        {"b", std::string(cp::kMaxTextBytes + 1, 'n')},
        {"c", "Pads"},
    };
    const auto limited = limit_midi_devices(listed);
    ASSERT_EQ(limited.size(), 2U);
    EXPECT_EQ(limited[0].id, "a");
    EXPECT_EQ(limited[1].id, "c");
}

TEST(MidiDeviceUtilsTest, KeepsAtMostMaxDevices) {
    std::vector<cp::MidiDevice> listed;
    for (std::size_t i = 0; i < cp::kMaxMidiDevices + 3; ++i) {
        listed.push_back({"port-" + std::to_string(i), "Port"});
    }
    const auto limited = limit_midi_devices(listed);
    ASSERT_EQ(limited.size(), cp::kMaxMidiDevices);
    EXPECT_EQ(limited.back().id, "port-" + std::to_string(cp::kMaxMidiDevices - 1));
}

}  // namespace
}  // namespace vocroz::session::detail
