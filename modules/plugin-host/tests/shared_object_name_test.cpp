// SPDX-License-Identifier: AGPL-3.0-only
//
// 共有オブジェクトの名前の規則の検証。

#include "detail/shared_object_name.h"

#include <string>

#include <gtest/gtest.h>

namespace vocroz::plugin_host::detail {
namespace {

TEST(SharedObjectNameTest, AcceptsAlphanumericDashAndUnderscore) {
    EXPECT_TRUE(is_valid_shared_object_name("plg-1234_abcDEF"));
    EXPECT_TRUE(is_valid_shared_object_name(std::string(kMaxSharedObjectNameBytes, 'a')));
}

TEST(SharedObjectNameTest, RejectsEmptyLongAndSeparators) {
    EXPECT_FALSE(is_valid_shared_object_name(""));
    EXPECT_FALSE(is_valid_shared_object_name(std::string(kMaxSharedObjectNameBytes + 1, 'a')));
    EXPECT_FALSE(is_valid_shared_object_name("a/b"));
    EXPECT_FALSE(is_valid_shared_object_name("Global\\x"));
    EXPECT_FALSE(is_valid_shared_object_name("a b"));
    EXPECT_FALSE(is_valid_shared_object_name("\xE3\x81\x82"));
}

}  // namespace
}  // namespace vocroz::plugin_host::detail
