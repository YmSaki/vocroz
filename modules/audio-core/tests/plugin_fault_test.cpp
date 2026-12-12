// SPDX-License-Identifier: AGPL-3.0-only
//
// PluginFault の単体テスト。印は立てたら下ろさないこと、最初の理由を残すことを検証する。

#include "vocroz/audio_core/plugin_fault.h"

#include <gtest/gtest.h>

namespace vocroz::audio_core {
namespace {

TEST(PluginFaultTest, StartsCleared) {
    const PluginFault fault;
    EXPECT_FALSE(fault.raised());
}

TEST(PluginFaultTest, StaysRaisedOnceRaised) {
    PluginFault fault;
    fault.raise();
    fault.raise();
    EXPECT_TRUE(fault.raised());
    EXPECT_EQ(fault.reason(), PluginProcessStatus::kFailed);
}

TEST(PluginFaultTest, ReportsOkReasonWhileCleared) {
    const PluginFault fault;
    EXPECT_EQ(fault.reason(), PluginProcessStatus::kOk);
}

TEST(PluginFaultTest, KeepsFirstReason) {
    PluginFault fault;
    fault.raise(PluginProcessStatus::kHostLost);
    fault.raise(PluginProcessStatus::kNotResponding);
    EXPECT_TRUE(fault.raised());
    EXPECT_EQ(fault.reason(), PluginProcessStatus::kHostLost);
}

TEST(PluginFaultTest, TreatsOkReasonAsFailure) {
    PluginFault fault;
    fault.raise(PluginProcessStatus::kOk);
    EXPECT_TRUE(fault.raised());
    EXPECT_EQ(fault.reason(), PluginProcessStatus::kFailed);
}

}  // namespace
}  // namespace vocroz::audio_core
