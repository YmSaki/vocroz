// SPDX-License-Identifier: AGPL-3.0-only
//
// canonical_name() のテスト。JSON に書く正規名と同じ名前を返すことを確かめる。

#include "vocroz/control_protocol/state_names.h"

#include <gtest/gtest.h>

namespace vocroz::control_protocol {
namespace {

TEST(StateNamesTest, ReturnsCanonicalNamesUsedInJson) {
    EXPECT_EQ(canonical_name(SessionState::kIdle), "IDLE");
    EXPECT_EQ(canonical_name(SessionState::kError), "ERROR");
    EXPECT_EQ(canonical_name(OutputDeviceState::kLost), "LOST");
    EXPECT_EQ(canonical_name(ClientState::kWaitingApproval), "WAITING_APPROVAL");
}

}  // namespace
}  // namespace vocroz::control_protocol
