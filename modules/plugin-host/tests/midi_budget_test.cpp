// SPDX-License-Identifier: AGPL-3.0-only
//
// MidiBudget（上限を超えた MIDI を、止める側を優先して絞る規則）の検証。

#include "detail/midi_budget.h"

#include <array>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/audio_core/midi_message.h"

namespace vocroz::plugin_host::detail {
namespace {

using audio_core::make_note_off;
using audio_core::MidiEvent;

MidiEvent make_note_on(std::uint8_t channel, std::uint8_t note, std::uint8_t velocity) {
    const std::array<std::uint8_t, 3> bytes = {static_cast<std::uint8_t>(0x90U | channel), note,
                                               velocity};
    return audio_core::make_midi_event(bytes);
}

TEST(MidiBudgetTest, AdmitsEverythingWithinCapacity) {
    const std::vector<MidiEvent> events = {make_note_on(0, 60, 100), make_note_off(0, 60)};
    MidiBudget budget(4, events);
    EXPECT_TRUE(budget.admit(events[0]));
    EXPECT_TRUE(budget.admit(events[1]));
}

TEST(MidiBudgetTest, KeepsReleasesOverNoteOnsWhenOverCapacity) {
    // 上限 2 に Note On 2 件と Note Off 2 件。Note Off だけを残す。
    const std::vector<MidiEvent> first = {make_note_on(0, 60, 100), make_note_off(0, 61)};
    const std::vector<MidiEvent> second = {make_note_on(0, 62, 100), make_note_off(0, 63)};
    MidiBudget budget(2, first, second);
    EXPECT_FALSE(budget.admit(first[0]));
    EXPECT_TRUE(budget.admit(first[1]));
    EXPECT_FALSE(budget.admit(second[0]));
    EXPECT_TRUE(budget.admit(second[1]));
}

TEST(MidiBudgetTest, FillsRemainingCapacityWithNoteOnsInOrder) {
    const std::vector<MidiEvent> events = {make_note_on(0, 60, 100), make_note_on(0, 61, 100),
                                           make_note_off(0, 62)};
    MidiBudget budget(2, events);
    EXPECT_TRUE(budget.admit(events[0]));
    EXPECT_FALSE(budget.admit(events[1]));
    EXPECT_TRUE(budget.admit(events[2]));
}

}  // namespace
}  // namespace vocroz::plugin_host::detail
