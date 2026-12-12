// SPDX-License-Identifier: AGPL-3.0-only
//
// previous_exit.h の単体テスト。前回の異常終了の判定の規則と、記録の形式を確かめる。

#include "previous_exit.h"

#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace vocroz::engine {
namespace {

const std::string kOlderDump = "pa-engine-20261108-100000-1.dmp";
const std::string kNewerDump = "pa-engine-20261109-120000-4.dmp";

TEST(PreviousExitTest, NoRecordIsNotReportedEvenWithOldDumps) {
    // 記録を持たない版から更新した直後は、古いダンプが残っていても今回の起動とは関係がない。
    EXPECT_EQ(judge_previous_exit(std::nullopt, {kOlderDump}), PreviousExit::kNoRecord);
}

TEST(PreviousExitTest, RunningRecordMeansUncleanExit) {
    EXPECT_EQ(judge_previous_exit(format_run_record(RunState::kRunning, ""), {}),
              PreviousExit::kUnclean);
    EXPECT_EQ(judge_previous_exit(format_run_record(RunState::kRunning, kOlderDump), {kOlderDump}),
              PreviousExit::kUnclean);
}

TEST(PreviousExitTest, CleanRecordWithoutNewDumpsIsClean) {
    EXPECT_EQ(judge_previous_exit(format_run_record(RunState::kClean, ""), {}),
              PreviousExit::kClean);
    EXPECT_EQ(judge_previous_exit(format_run_record(RunState::kClean, kNewerDump),
                                  {kOlderDump, kNewerDump, "notes.txt"}),
              PreviousExit::kClean);
}

// 正常終了の印を書いた後、破棄の途中で落ちると、記録より新しいダンプが残る。
TEST(PreviousExitTest, CleanRecordWithNewerDumpIsUnclean) {
    EXPECT_EQ(judge_previous_exit(format_run_record(RunState::kClean, kOlderDump),
                                  {kOlderDump, kNewerDump}),
              PreviousExit::kUnclean);
    EXPECT_EQ(judge_previous_exit(format_run_record(RunState::kClean, ""), {kOlderDump}),
              PreviousExit::kUnclean);
}

TEST(PreviousExitTest, IgnoresFilesThatAreNotEngineDumps) {
    EXPECT_EQ(judge_previous_exit(format_run_record(RunState::kClean, ""),
                                  {"notes.txt", "remote-pa-20261201-000000-1.dmp"}),
              PreviousExit::kClean);
}

// 書きかけで落ちた記録や壊れた記録は、知らせない側ではなく知らせる側に倒す。
TEST(PreviousExitTest, MalformedRecordIsTreatedAsUnclean) {
    const std::vector<std::string> malformed{
        "",
        "vocroz-engine-run/1\n",
        "vocroz-engine-run/1\nstate=clean\n",
        "vocroz-engine-run/2\nstate=clean\nnewest_dump=\n",
        "vocroz-engine-run/1\nstate=stopped\nnewest_dump=\n",
        "vocroz-engine-run/1\nstate=clean\nnewest_dump=notes.txt\n",
        "vocroz-engine-run/1\nstate=clean\nnewest_dump=\nextra=1\n",
    };
    for (const auto& record : malformed) {
        EXPECT_EQ(judge_previous_exit(record, {}), PreviousExit::kUnclean) << record;
    }
}

TEST(PreviousExitTest, FormatsRecordAsLines) {
    EXPECT_EQ(format_run_record(RunState::kClean, kOlderDump),
              "vocroz-engine-run/1\nstate=clean\nnewest_dump=" + kOlderDump + "\n");
    EXPECT_EQ(format_run_record(RunState::kRunning, ""),
              "vocroz-engine-run/1\nstate=running\nnewest_dump=\n");
}

TEST(PreviousExitTest, NewestCrashDumpPicksLatestEngineDump) {
    EXPECT_EQ(newest_crash_dump({kNewerDump, "zzz.txt", kOlderDump}), kNewerDump);
    EXPECT_EQ(newest_crash_dump({"notes.txt"}), "");
}

}  // namespace
}  // namespace vocroz::engine
