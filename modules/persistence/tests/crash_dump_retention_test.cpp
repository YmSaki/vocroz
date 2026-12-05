// SPDX-License-Identifier: AGPL-3.0-only
//
// select_stale_crash_dumps() の単体テスト。

#include "crash_dump_retention.h"

#include <gtest/gtest.h>

#include "persistence_constants.h"

namespace vocroz::persistence {
namespace {

TEST(CrashDumpRetentionTest, SelectsOldestDumpsBeyondTheLimit) {
    const std::vector<std::string> names{
        "pa-engine-20261108-100000-1.dmp", "pa-engine-20261109-090000-2.dmp",
        "pa-engine-20261107-235959-3.dmp", "pa-engine-20261109-120000-4.dmp"};
    EXPECT_EQ(select_stale_crash_dumps(names, "pa-engine-", 2),
              (std::vector<std::string>{"pa-engine-20261108-100000-1.dmp",
                                        "pa-engine-20261107-235959-3.dmp"}));
}

TEST(CrashDumpRetentionTest, KeepsEverythingWithinTheLimit) {
    EXPECT_TRUE(
        select_stale_crash_dumps({"pa-engine-20261108-100000-1.dmp"}, "pa-engine-", 4).empty());
}

// 利用者が置いたファイルや、ほかのプロセスのダンプは消さない。
TEST(CrashDumpRetentionTest, IgnoresFilesThatAreNotEngineDumps) {
    const std::vector<std::string> names{"notes.txt", "remote-pa-20261101-000000-1.dmp",
                                         "pa-engine-.dmp", "pa-engine-20261109-120000-4.dmp"};
    EXPECT_TRUE(select_stale_crash_dumps(names, "pa-engine-", 0) ==
                std::vector<std::string>{"pa-engine-20261109-120000-4.dmp"});
}

// remote-pa は pa-engine と同じフォルダに書くので、互いの件数に数えず、互いのダンプを消さない。
TEST(CrashDumpRetentionTest, CountsEachProcessSeparately) {
    const std::vector<std::string> names{
        "pa-engine-20261101-000000-1.dmp", "pa-engine-20261102-000000-2.dmp",
        "remote-pa-20261103-000000-3.dmp", "remote-pa-20261104-000000-4.dmp",
        "remote-pa-20261105-000000-5.dmp"};
    EXPECT_EQ(select_stale_crash_dumps(names, "remote-pa-", 2),
              std::vector<std::string>{"remote-pa-20261103-000000-3.dmp"});
    EXPECT_TRUE(select_stale_crash_dumps(names, "pa-engine-", 2).empty());
}

// 起動時の上限は、次のクラッシュの分を空けて 5 件にとどまる数にする。
TEST(CrashDumpRetentionTest, KeepsRoomForTheNextDumpAtStartup) {
    std::vector<std::string> names;
    for (int i = 0; i < 7; ++i) {
        names.push_back("remote-pa-2026110" + std::to_string(i + 1) + "-000000-1.dmp");
    }
    const auto stale = select_stale_crash_dumps(names, "remote-pa-", kCrashDumpsKeptAtStartup);
    EXPECT_EQ(names.size() - stale.size() + 1, std::size_t{5});
    EXPECT_EQ(stale, (std::vector<std::string>{"remote-pa-20261103-000000-1.dmp",
                                               "remote-pa-20261102-000000-1.dmp",
                                               "remote-pa-20261101-000000-1.dmp"}));
}

}  // namespace
}  // namespace vocroz::persistence
