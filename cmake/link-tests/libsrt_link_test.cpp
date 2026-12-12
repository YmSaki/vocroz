// SPDX-License-Identifier: AGPL-3.0-only
//
// libsrt（暗号は Mbed TLS）のリンク確認テスト。初期化とソケットの作成、passphrase の設定（Mbed TLS
// を使う暗号の設定）だけを呼ぶ。送受信は video-io の tests/srt_stream_publisher_test.cpp
// で確かめる。

#include <string_view>

#include <gtest/gtest.h>
#include <srt.h>

namespace {

TEST(LibsrtLinkTest, CreatesAnEncryptedLiveSocket) {
    ASSERT_GE(srt_startup(), 0);
    const SRTSOCKET socket = srt_create_socket();
    ASSERT_NE(socket, SRT_INVALID_SOCK);
    constexpr std::string_view kPassphrase = "link-test-passphrase";
    EXPECT_NE(srt_setsockflag(socket, SRTO_PASSPHRASE, kPassphrase.data(),
                              static_cast<int>(kPassphrase.size())),
              SRT_ERROR);
    const int key_length = 32;
    EXPECT_NE(srt_setsockflag(socket, SRTO_PBKEYLEN, &key_length, sizeof(key_length)), SRT_ERROR);
    EXPECT_NE(srt_close(socket), SRT_ERROR);
    EXPECT_EQ(srt_cleanup(), 0);
}

}  // namespace
