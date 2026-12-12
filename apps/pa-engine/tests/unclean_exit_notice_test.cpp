// SPDX-License-Identifier: AGPL-3.0-only
//
// UncleanExitNotice の単体テスト。前回の異常終了の警告を、最初の hello の後に 1
// 回だけ送ることを確かめる。

#include "unclean_exit_notice.h"

#include <gtest/gtest.h>

#include "fakes/fake_ui_event_sink.h"

namespace vocroz::engine {
namespace {

namespace cp = control_protocol;

cp::UiToEngineMessage mute_command() {
    return cp::DiscreteCommand{"m-1.1", "master", 1, cp::SetMasterMute{true}};
}

TEST(UncleanExitNoticeTest, SendsWarningOnceAfterFirstHello) {
    session::FakeUiEventSink ui;
    UncleanExitNotice notice{ui, PreviousExit::kUnclean};

    notice.after_ui_message(mute_command());
    EXPECT_TRUE(ui.messages().empty());

    notice.after_ui_message(cp::Hello{});
    const auto sent = ui.all<cp::Notice>();
    ASSERT_EQ(sent.size(), 1U);
    EXPECT_EQ(sent[0].severity, cp::NoticeSeverity::kWarning);
    EXPECT_EQ(sent[0].code, kUncleanExitNoticeCode);

    // 画面を読み込み直しても、同じ警告を繰り返さない。
    notice.after_ui_message(cp::Hello{});
    EXPECT_EQ(ui.all<cp::Notice>().size(), 1U);
}

TEST(UncleanExitNoticeTest, SendsNothingAfterCleanExitOrFirstStart) {
    for (const auto previous : {PreviousExit::kClean, PreviousExit::kNoRecord}) {
        session::FakeUiEventSink ui;
        UncleanExitNotice notice{ui, previous};
        notice.after_ui_message(cp::Hello{});
        EXPECT_TRUE(ui.messages().empty());
    }
}

}  // namespace
}  // namespace vocroz::engine
