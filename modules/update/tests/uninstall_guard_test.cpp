// SPDX-License-Identifier: AGPL-3.0-only
//
// UninstallGuard（稼働中のアンインストールの確認）の単体テスト。

#include "vocroz/update/uninstall_guard.h"

#include <gtest/gtest.h>

#include "fakes/fake_session_monitor.h"
#include "fakes/fake_uninstall_prompt.h"

namespace vocroz::update {
namespace {

class UninstallGuardTest : public ::testing::Test {
protected:
    fakes::FakeSessionMonitor session_monitor_;
    fakes::FakeUninstallPrompt prompt_;
    UninstallGuard guard_{session_monitor_, prompt_};
};

TEST_F(UninstallGuardTest, ProceedsWithoutPromptWhenNoSessionIsActive) {
    // 稼働していなければモーダルを出さない（確認を出すのはセッションの稼働中だけ）。
    EXPECT_EQ(guard_.check(true), UninstallVerdict::kProceed);
    EXPECT_EQ(guard_.check(false), UninstallVerdict::kProceed);
    EXPECT_EQ(prompt_.asked, 0);
}

TEST_F(UninstallGuardTest, EndsSessionWhenUserConfirms) {
    session_monitor_.active = true;
    prompt_.answer = true;
    EXPECT_EQ(guard_.check(true), UninstallVerdict::kEndSessionAndProceed);
    EXPECT_EQ(prompt_.asked, 1);
}

TEST_F(UninstallGuardTest, CancelsWhenUserDeclines) {
    session_monitor_.active = true;
    prompt_.answer = false;
    EXPECT_EQ(guard_.check(true), UninstallVerdict::kCancelledByUser);
    EXPECT_EQ(prompt_.asked, 1);
}

TEST_F(UninstallGuardTest, BlocksWithoutPromptWhenUiCannotAsk) {
    // 表示なしのアンインストールでは尋ねられないので、稼働中なら削除しない。
    session_monitor_.active = true;
    prompt_.answer = true;
    EXPECT_EQ(guard_.check(false), UninstallVerdict::kBlockedWithoutPrompt);
    EXPECT_EQ(prompt_.asked, 0);
}

}  // namespace
}  // namespace vocroz::update
