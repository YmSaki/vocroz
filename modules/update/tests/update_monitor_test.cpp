// SPDX-License-Identifier: AGPL-3.0-only
//
// UpdateMonitor の単体テスト。確認を始める時刻（起動時、24 時間ごと、手動）、
// pa-updater の終了コードの解釈、本番中と確認中の適用の拒否を、フェイクのランチャーで確かめる。

#include "vocroz/update/update_monitor.h"

#include <chrono>

#include <gtest/gtest.h>

#include "vocroz/update/updater_exit_code.h"

#include "fakes/fake_clock.h"
#include "fakes/fake_updater_launcher.h"

namespace vocroz::update {
namespace {

using std::chrono::hours;
using std::chrono::minutes;

class UpdateMonitorTest : public ::testing::Test {
protected:
    /// 起動時の自動の確認を始めて、指定の終了コードで終わらせる。
    std::optional<CheckReport> check_and_finish(int code, std::string output = {}) {
        EXPECT_FALSE(monitor.poll());
        launcher.finish(code, std::move(output));
        return monitor.poll();
    }

    common::FakeClock clock;
    fakes::FakeUpdaterLauncher launcher;
    UpdateMonitor monitor{launcher, clock, /*automatic_checks=*/true};
};

TEST_F(UpdateMonitorTest, ChecksOnStartupAndEvery24Hours) {
    EXPECT_EQ(monitor.status().phase, UpdatePhase::kIdle);
    EXPECT_FALSE(monitor.poll());
    EXPECT_EQ(launcher.check_starts, 1);
    EXPECT_EQ(monitor.status().phase, UpdatePhase::kChecking);

    launcher.finish(kUpdaterExitOk);
    ASSERT_TRUE(monitor.poll());
    clock.advance(hours{23} + minutes{59});
    EXPECT_FALSE(monitor.poll());
    EXPECT_EQ(launcher.check_starts, 1);
    clock.advance(minutes{1});
    EXPECT_FALSE(monitor.poll());
    EXPECT_EQ(launcher.check_starts, 2);
}

TEST_F(UpdateMonitorTest, DoesNotCheckAutomaticallyWhenDisabledButAllowsManualCheck) {
    UpdateMonitor manual_only{launcher, clock, /*automatic_checks=*/false};
    EXPECT_FALSE(manual_only.poll());
    clock.advance(hours{48});
    EXPECT_FALSE(manual_only.poll());
    EXPECT_EQ(launcher.check_starts, 0);

    ASSERT_TRUE(manual_only.request_check());
    EXPECT_EQ(launcher.check_starts, 1);
    EXPECT_EQ(manual_only.status().phase, UpdatePhase::kChecking);
}

TEST_F(UpdateMonitorTest, ExitCodeZeroMeansUpToDate) {
    const auto report = check_and_finish(kUpdaterExitOk);
    ASSERT_TRUE(report);
    EXPECT_EQ(report->result, CheckResult::kUpToDate);
    EXPECT_FALSE(report->requested_by_user);
    EXPECT_EQ(monitor.status().phase, UpdatePhase::kIdle);
    EXPECT_EQ(monitor.status().last_check, CheckResult::kUpToDate);
    EXPECT_FALSE(monitor.status().available);
}

TEST_F(UpdateMonitorTest, ExitCodeTenReportsTheStagedVersionFromTheOutput) {
    const auto report = check_and_finish(kUpdaterExitUpdateStaged, "1.2.3\r\n");
    ASSERT_TRUE(report);
    EXPECT_EQ(report->result, CheckResult::kAvailable);
    EXPECT_TRUE(report->newly_available);
    ASSERT_TRUE(monitor.status().available);
    EXPECT_EQ(to_string(*monitor.status().available), "1.2.3");
    EXPECT_EQ(monitor.status().last_check, CheckResult::kAvailable);
}

TEST_F(UpdateMonitorTest, SameVersionFoundAgainIsNotNewlyAvailable) {
    ASSERT_TRUE(check_and_finish(kUpdaterExitUpdateStaged, "1.2.3\n"));
    clock.advance(kAutomaticCheckInterval);
    const auto again = check_and_finish(kUpdaterExitUpdateStaged, "1.2.3\n");
    ASSERT_TRUE(again);
    EXPECT_EQ(again->result, CheckResult::kAvailable);
    EXPECT_FALSE(again->newly_available);
}

TEST_F(UpdateMonitorTest, ExitCodeTenWithoutAVersionIsAFailure) {
    const auto report = check_and_finish(kUpdaterExitUpdateStaged, "not a version\n");
    ASSERT_TRUE(report);
    EXPECT_EQ(report->result, CheckResult::kFailed);
    EXPECT_FALSE(monitor.status().available);
}

TEST_F(UpdateMonitorTest, RejectedPackageClearsTheAvailableVersion) {
    ASSERT_TRUE(check_and_finish(kUpdaterExitUpdateStaged, "1.2.3\n"));
    clock.advance(kAutomaticCheckInterval);
    const auto report = check_and_finish(kUpdaterExitRejected);
    ASSERT_TRUE(report);
    EXPECT_EQ(report->result, CheckResult::kRejected);
    EXPECT_FALSE(monitor.status().available);
}

TEST_F(UpdateMonitorTest, NetworkFailureKeepsThePreviouslyVerifiedVersion) {
    ASSERT_TRUE(check_and_finish(kUpdaterExitUpdateStaged, "1.2.3\n"));
    clock.advance(kAutomaticCheckInterval);
    const auto report = check_and_finish(kUpdaterExitFatal);
    ASSERT_TRUE(report);
    EXPECT_EQ(report->result, CheckResult::kFailed);
    EXPECT_EQ(monitor.status().last_check, CheckResult::kFailed);
    ASSERT_TRUE(monitor.status().available);
    EXPECT_EQ(to_string(*monitor.status().available), "1.2.3");
}

TEST_F(UpdateMonitorTest, UnknownExitCodeIsAFailure) {
    const auto report = check_and_finish(kUpdaterExitUsage);
    ASSERT_TRUE(report);
    EXPECT_EQ(report->result, CheckResult::kFailed);
}

TEST_F(UpdateMonitorTest, LaunchFailureIsReportedOnceAndRetriedAfter24Hours) {
    launcher.can_start_check = false;
    const auto report = monitor.poll();
    ASSERT_TRUE(report);
    EXPECT_EQ(report->result, CheckResult::kFailed);
    EXPECT_EQ(monitor.status().phase, UpdatePhase::kIdle);
    EXPECT_FALSE(monitor.poll());
    EXPECT_EQ(launcher.check_starts, 1);
    clock.advance(kAutomaticCheckInterval);
    EXPECT_TRUE(monitor.poll());
    EXPECT_EQ(launcher.check_starts, 2);
}

TEST_F(UpdateMonitorTest, ManualCheckIsMarkedAndResetsTheSchedule) {
    ASSERT_TRUE(check_and_finish(kUpdaterExitOk));
    clock.advance(hours{20});
    ASSERT_TRUE(monitor.request_check());
    launcher.finish(kUpdaterExitOk);
    const auto report = monitor.poll();
    ASSERT_TRUE(report);
    EXPECT_TRUE(report->requested_by_user);
    // 手動の確認から 24 時間たつまで、自動の確認はしない。
    clock.advance(hours{23});
    EXPECT_FALSE(monitor.poll());
    EXPECT_EQ(launcher.check_starts, 2);
}

TEST_F(UpdateMonitorTest, RejectsCheckWhileChecking) {
    EXPECT_FALSE(monitor.poll());
    const auto result = monitor.request_check();
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), UpdateRequestError::kBusy);
    EXPECT_EQ(launcher.check_starts, 1);
}

TEST_F(UpdateMonitorTest, AppliesOnlyWhenAnUpdateIsAvailableAndNoSessionIsActive) {
    auto no_update = monitor.request_apply(/*session_active=*/false);
    ASSERT_FALSE(no_update);
    EXPECT_EQ(no_update.error(), UpdateRequestError::kNoUpdate);

    EXPECT_FALSE(monitor.poll());
    auto checking = monitor.request_apply(false);
    ASSERT_FALSE(checking);
    EXPECT_EQ(checking.error(), UpdateRequestError::kBusy);

    launcher.finish(kUpdaterExitUpdateStaged, "1.2.3\n");
    ASSERT_TRUE(monitor.poll());
    auto in_session = monitor.request_apply(/*session_active=*/true);
    ASSERT_FALSE(in_session);
    EXPECT_EQ(in_session.error(), UpdateRequestError::kSessionActive);
    EXPECT_EQ(launcher.apply_starts, 0);

    const auto before = monitor.status().revision;
    ASSERT_TRUE(monitor.request_apply(false));
    EXPECT_EQ(launcher.apply_starts, 1);
    EXPECT_EQ(monitor.status().phase, UpdatePhase::kApplying);
    EXPECT_GT(monitor.status().revision, before);

    // 適用を始めたら、確認も適用ももう受け付けない。
    EXPECT_FALSE(monitor.request_check());
    EXPECT_FALSE(monitor.request_apply(false));
}

TEST_F(UpdateMonitorTest, ApplyLaunchFailureLeavesTheStateUnchanged) {
    ASSERT_TRUE(check_and_finish(kUpdaterExitUpdateStaged, "1.2.3\n"));
    launcher.can_start_apply = false;
    const auto before = monitor.status();
    const auto result = monitor.request_apply(false);
    ASSERT_FALSE(result);
    EXPECT_EQ(result.error(), UpdateRequestError::kLaunchFailed);
    EXPECT_EQ(monitor.status(), before);
}

TEST_F(UpdateMonitorTest, RevisionAdvancesOnEveryChange) {
    const auto start = monitor.status().revision;
    EXPECT_FALSE(monitor.poll());
    EXPECT_EQ(monitor.status().revision, start + 1);
    launcher.finish(kUpdaterExitOk);
    ASSERT_TRUE(monitor.poll());
    EXPECT_EQ(monitor.status().revision, start + 2);
    // 変わらなければ進まない。
    EXPECT_FALSE(monitor.poll());
    EXPECT_EQ(monitor.status().revision, start + 2);
}

}  // namespace
}  // namespace vocroz::update
