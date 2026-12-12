// SPDX-License-Identifier: AGPL-3.0-only
//
// static_key_fingerprint() の単体テスト。

#include "vocroz/transport/key_fingerprint.h"

#include <gtest/gtest.h>

namespace vocroz::transport {
namespace {

TEST(KeyFingerprintTest, IsDeterministicForTheSameKey) {
    PublicKey key{};
    key[0] = 0x42;
    const auto first = static_key_fingerprint(key);
    const auto second = static_key_fingerprint(key);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    EXPECT_EQ(first.value(), second.value());
}

TEST(KeyFingerprintTest, DiffersWhenOneBitOfTheKeyChanges) {
    PublicKey key{};
    PublicKey other = key;
    other[31] ^= 0x01;
    EXPECT_NE(static_key_fingerprint(key).value(), static_key_fingerprint(other).value());
}

TEST(KeyFingerprintTest, MatchesTheFixedVector) {
    // 配布済みの招待 URL の指紋が版の更新で変わらないことを、固定の値で確かめる。
    PublicKey key{};
    for (std::size_t i = 0; i < key.size(); ++i) {
        key[i] = static_cast<std::uint8_t>(i);
    }
    const auto fingerprint = static_key_fingerprint(key);
    ASSERT_TRUE(fingerprint);
    // Python の hashlib.blake2b(bytes(range(32)), digest_size=16, person=b"VOCROZ-HOSTKEY-1")
    // の値。
    const KeyFingerprint expected = {0x8e, 0xc2, 0xe5, 0xc0, 0x88, 0x04, 0xe2, 0xbb,
                                     0xa7, 0xda, 0x22, 0xb4, 0xf2, 0x5f, 0xc3, 0x14};
    EXPECT_EQ(fingerprint.value(), expected);
}

}  // namespace
}  // namespace vocroz::transport
