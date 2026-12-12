// SPDX-License-Identifier: AGPL-3.0-only
//
// 1 回の処理に渡せる件数を超えた MIDI イベントを、止める側のイベントを優先して絞る規則。
// 止める側のイベント（Note Off、サステインのオフ、All Notes Off など）を落とすと音残りになるので、
// 上限の枠をまず止める側に割り当て、残りを発音側に回す。並びは元のまま保ち、同じ位置の Note On と
// Note Off の順序を入れ替えない。インプロセスの処理（JucePluginProcessor）と、アウトオブプロセスの
// 受け渡し（IsolatedPluginProcessor）が同じ規則を使う。
#pragma once

#include <cstddef>
#include <span>

#include "vocroz/audio_core/midi_event.h"
#include "vocroz/audio_core/realtime.h"

namespace vocroz::plugin_host::detail {

/// 上限までの MIDI イベントを選ぶ。イベントを並びの順に admit() へ渡し、true のものだけを使う。
/// スレッド安全性: オーディオスレッドから呼び出し可能。ヒープを確保しない。
class MidiBudget {
public:
    /// @param capacity 使えるイベントの件数
    /// @param first    渡す予定のイベントの前半
    /// @param second   渡す予定のイベントの後半（first の後に続ける）
    MidiBudget(std::size_t capacity, std::span<const audio_core::MidiEvent> first,
               std::span<const audio_core::MidiEvent> second = {}) noexcept VOCROZ_NONBLOCKING;

    /// イベントを使うかを決め、使うなら枠を 1 つ減らす。
    /// @return 使うなら true
    [[nodiscard]] bool admit(const audio_core::MidiEvent& event) noexcept VOCROZ_NONBLOCKING;

private:
    std::size_t release_budget_;
    std::size_t other_budget_;
};

}  // namespace vocroz::plugin_host::detail
