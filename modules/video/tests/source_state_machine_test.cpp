// SPDX-License-Identifier: AGPL-3.0-only
//
// ソースの取り込みの状態の遷移表の単体テスト。

#include "state/source_state_machine.h"

#include <gtest/gtest.h>

#include "vocroz/video/source_status.h"

namespace vocroz::video::state {
namespace {

using E = SourceStatusEvent;
using S = VideoSourceStatus;

TEST(SourceStateMachineTest, PendingMovesToActiveLostOrUnsupported) {
    EXPECT_EQ(next_state(S::kPending, E::kAcquired), S::kActive);
    EXPECT_EQ(next_state(S::kPending, E::kLost), S::kLost);
    EXPECT_EQ(next_state(S::kPending, E::kUnsupported), S::kUnsupported);
    EXPECT_EQ(next_state(S::kPending, E::kReset), std::nullopt);
}

TEST(SourceStateMachineTest, ActiveSourceIsLostWhenTargetDisappears) {
    EXPECT_EQ(next_state(S::kActive, E::kLost), S::kLost);
    EXPECT_EQ(next_state(S::kActive, E::kAcquired), std::nullopt);
    EXPECT_EQ(next_state(S::kActive, E::kReset), S::kPending);
}

TEST(SourceStateMachineTest, LostSourceReturnsOnlyThroughReset) {
    // 喪失の通知と行き違いに届いた古い kAcquired で、取り込みに戻さない。
    EXPECT_EQ(next_state(S::kLost, E::kAcquired), std::nullopt);
    EXPECT_EQ(next_state(S::kLost, E::kLost), std::nullopt);
    EXPECT_EQ(next_state(S::kLost, E::kUnsupported), std::nullopt);
    EXPECT_EQ(next_state(S::kLost, E::kReset), S::kPending);
}

TEST(SourceStateMachineTest, UnsupportedSourceReturnsOnlyThroughReset) {
    EXPECT_EQ(next_state(S::kUnsupported, E::kAcquired), std::nullopt);
    EXPECT_EQ(next_state(S::kUnsupported, E::kReset), S::kPending);
}

TEST(SourceStateMachineTest, PublicFunctionUsesTheSameTable) {
    EXPECT_EQ(next_source_status(S::kActive, E::kLost), S::kLost);
    EXPECT_EQ(next_source_status(S::kLost, E::kAcquired), std::nullopt);
}

}  // namespace
}  // namespace vocroz::video::state
