// SPDX-License-Identifier: AGPL-3.0-only
//
// RunRecordFile
// の単体テスト。一時フォルダで、起動と終了の印の書き方と、次の起動での判定を確かめる。

#include "run_record_file.h"

#include <fstream>
#include <string>

#include <gtest/gtest.h>

#include "fakes/fake_logger.h"
#include "support/temp_directory.h"

namespace vocroz::engine {
namespace {

class RunRecordFileTest : public ::testing::Test {
protected:
    [[nodiscard]] RunRecordFile make() {
        return RunRecordFile{dir_.path() / kRunRecordFileName, dir_.path() / "crash", logger_};
    }

    void put_dump(const std::string& name) {
        std::filesystem::create_directories(dir_.path() / "crash");
        std::ofstream{dir_.path() / "crash" / name} << "dump";
    }

    TempDirectory dir_;
    common::FakeLogger logger_;
};

TEST_F(RunRecordFileTest, FirstStartHasNoRecord) {
    auto record = make();
    EXPECT_EQ(record.begin(), PreviousExit::kNoRecord);
}

TEST_F(RunRecordFileTest, CleanShutdownIsReportedAsClean) {
    {
        auto first = make();
        (void)first.begin();
        first.mark_clean();
    }
    auto second = make();
    EXPECT_EQ(second.begin(), PreviousExit::kClean);
}

// 強制終了やクラッシュでは mark_clean() が呼ばれず、「実行中」の記録が残る。
TEST_F(RunRecordFileTest, MissingCleanMarkIsReportedAsUnclean) {
    {
        auto first = make();
        (void)first.begin();
    }
    auto second = make();
    EXPECT_EQ(second.begin(), PreviousExit::kUnclean);
    // 異常終了を知らせた次の起動では、もう知らせない（今回は正常に終わったとして）。
    second.mark_clean();
    auto third = make();
    EXPECT_EQ(third.begin(), PreviousExit::kClean);
}

TEST_F(RunRecordFileTest, DumpWrittenAfterCleanMarkIsReportedAsUnclean) {
    put_dump("pa-engine-20261108-100000-1.dmp");
    {
        auto first = make();
        (void)first.begin();
        first.mark_clean();
    }
    // 正常終了の印を書いた後の破棄の途中で落ちた。
    put_dump("pa-engine-20261108-110000-1.dmp");
    auto second = make();
    EXPECT_EQ(second.begin(), PreviousExit::kUnclean);
}

TEST_F(RunRecordFileTest, MarkCleanWithoutBeginWritesNothing) {
    auto record = make();
    record.mark_clean();
    EXPECT_FALSE(std::filesystem::exists(dir_.path() / kRunRecordFileName));
}

}  // namespace
}  // namespace vocroz::engine
