// SPDX-License-Identifier: AGPL-3.0-only
//
// MidiBudget の実装。

#include "detail/midi_budget.h"

#include <algorithm>

#include "vocroz/audio_core/midi_message.h"

namespace vocroz::plugin_host::detail {
namespace {

[[nodiscard]] std::size_t count_releases(std::span<const audio_core::MidiEvent> events) noexcept
    VOCROZ_NONBLOCKING {
    return static_cast<std::size_t>(std::count_if(
        events.begin(), events.end(),
        [](const audio_core::MidiEvent& event) { return audio_core::is_release_message(event); }));
}

}  // namespace

MidiBudget::MidiBudget(std::size_t capacity, std::span<const audio_core::MidiEvent> first,
                       std::span<const audio_core::MidiEvent> second) noexcept VOCROZ_NONBLOCKING
    : release_budget_(capacity),
      other_budget_(capacity - std::min(count_releases(first) + count_releases(second), capacity)) {
}

bool MidiBudget::admit(const audio_core::MidiEvent& event) noexcept VOCROZ_NONBLOCKING {
    std::size_t& budget = audio_core::is_release_message(event) ? release_budget_ : other_budget_;
    if (budget == 0) {
        return false;
    }
    --budget;
    return true;
}

}  // namespace vocroz::plugin_host::detail
