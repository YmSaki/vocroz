// SPDX-License-Identifier: AGPL-3.0-only
//
// Base64 の符号化と復号の単体テスト（RFC 4648 の 10 節の例）。

#include "detail/base64_utils.h"

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace vocroz::video::detail {
namespace {

std::vector<std::uint8_t> bytes_of(const std::string& text) {
    return {text.begin(), text.end()};
}

TEST(Base64UtilsTest, EncodesRfc4648Examples) {
    EXPECT_EQ(encode_base64(bytes_of("")), "");
    EXPECT_EQ(encode_base64(bytes_of("f")), "Zg==");
    EXPECT_EQ(encode_base64(bytes_of("fo")), "Zm8=");
    EXPECT_EQ(encode_base64(bytes_of("foo")), "Zm9v");
    EXPECT_EQ(encode_base64(bytes_of("foobar")), "Zm9vYmFy");
}

TEST(Base64UtilsTest, RoundTripsAllByteValues) {
    std::vector<std::uint8_t> all;
    for (int i = 0; i < 256; ++i) {
        all.push_back(static_cast<std::uint8_t>(i));
    }
    EXPECT_EQ(decode_base64(encode_base64(all)), all);
}

TEST(Base64UtilsTest, RejectsMalformedText) {
    EXPECT_FALSE(decode_base64("Zg="));        // 長さが 4 の倍数でない
    EXPECT_FALSE(decode_base64("Zg=a"));       // パディングの位置の誤り
    EXPECT_FALSE(decode_base64("Zh=="));       // 余りのビットが 0 でない
    EXPECT_FALSE(decode_base64("Zm9v Zm9v"));  // 空白
    EXPECT_FALSE(decode_base64("Zm9-"));       // base64url の文字
}

}  // namespace
}  // namespace vocroz::video::detail
