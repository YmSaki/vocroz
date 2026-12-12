// SPDX-License-Identifier: AGPL-3.0-only
//
// ソースの取り込みの状態の遷移表。

#include "state/source_state_machine.h"

#include <array>
#include <cstddef>

namespace vocroz::video::state {
namespace {

using S = VideoSourceStatus;

constexpr std::size_t kStateCount = 4;
constexpr std::size_t kEventCount = 4;

using Row = std::array<std::optional<S>, kEventCount>;

// その状態で受け付けないイベント。
constexpr std::optional<S> kNo = std::nullopt;

// 行は状態（VideoSourceStatus の宣言順）、列はイベント（SourceStatusEvent の宣言順）。
// ACTIVE の kAcquired は変化がないので受け付けない（通知を重ねて出さないため）。
// LOST と UNSUPPORTED は kReset でだけ抜ける。LOST の後に届いた kAcquired（喪失の通知と行き違いに
// 届いた古い通知）で取り込みに戻さない。
// 遷移表として縦横をそろえて読めるよう、自動整形を止める。
// clang-format off
constexpr std::array<Row, kStateCount> kTransitions{{
    //  Acquired    Lost      Unsupported      Reset
    {S::kActive, S::kLost, S::kUnsupported, kNo},          // PENDING
    {kNo,        S::kLost, S::kUnsupported, S::kPending},  // ACTIVE
    {kNo,        kNo,      kNo,             S::kPending},  // LOST
    {kNo,        kNo,      kNo,             S::kPending},  // UNSUPPORTED
}};
// clang-format on

}  // namespace

std::optional<S> next_state(S current, SourceStatusEvent event) noexcept {
    return kTransitions[static_cast<std::size_t>(current)][static_cast<std::size_t>(event)];
}

}  // namespace vocroz::video::state
