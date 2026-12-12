// SPDX-License-Identifier: AGPL-3.0-only
//
// crash_dump_file_prefix() と is_crash_dump_name() の単体テスト。

#include "vocroz/persistence/crash_dump_names.h"

#include <gtest/gtest.h>

namespace vocroz::persistence {
namespace {

TEST(CrashDumpNamesTest, PrefixIsProcessNameAndHyphen) {
    EXPECT_EQ(crash_dump_file_prefix("pa-engine"), "pa-engine-");
}

TEST(CrashDumpNamesTest, MatchesOnlyThatProcessDumps) {
    const auto prefix = crash_dump_file_prefix("pa-engine");
    EXPECT_TRUE(is_crash_dump_name("pa-engine-20261109-120000-4.dmp", prefix));
    // 接頭辞と拡張子の間が空のもの、ほかのプロセスのダンプ、ダンプでないファイルは含めない。
    EXPECT_FALSE(is_crash_dump_name("pa-engine-.dmp", prefix));
    EXPECT_FALSE(is_crash_dump_name("remote-pa-20261109-120000-4.dmp", prefix));
    EXPECT_FALSE(is_crash_dump_name("pa-engine-20261109-120000-4.txt", prefix));
    EXPECT_FALSE(is_crash_dump_name("notes.txt", prefix));
}

}  // namespace
}  // namespace vocroz::persistence
