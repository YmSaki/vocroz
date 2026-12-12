// SPDX-License-Identifier: AGPL-3.0-only
//
// vocroz::common の version_info（version_line とバージョン、ソースの入手先）の単体テスト。

#include "vocroz/common/version_info.h"

#include <string>

#include <gtest/gtest.h>

#include "vocroz/version.h"

namespace vocroz::common {
namespace {

TEST(VersionLineTest, ContainsProductAppAndVersion) {
    const std::string expected = std::string{kProductName} + " pa-engine " + kVersion;
    EXPECT_EQ(version_line("pa-engine"), expected);
}

TEST(VersionLineTest, FormatsGivenVersionWithSameLayout) {
    const std::string expected = std::string{kProductName} + " pa-updater 0.1.0-alpha.2";
    EXPECT_EQ(version_line("pa-updater", "0.1.0-alpha.2"), expected);
}

TEST(VersionInfoTest, ExposesBuildTimeVersionAndSource) {
    EXPECT_EQ(product_version(), kVersion);
    EXPECT_EQ(source_url(), kSourceUrl);
    EXPECT_EQ(source_revision(), kSourceRevision);
    // 「このアプリについて」に表示する入手先は、空のまま配布しない。
    EXPECT_FALSE(source_url().empty());
}

}  // namespace
}  // namespace vocroz::common
