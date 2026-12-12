// SPDX-License-Identifier: AGPL-3.0-only
//
// load_static_keys() の単体テスト。保存した鍵の再利用と作り直しの条件を、親機と子機の両方で
// 確かめる。鍵の値がログに出ないことも確かめる。

#include "vocroz/session/static_key_loader.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "fakes/fake_logger.h"
#include "fakes/fake_secret_store.h"

namespace vocroz::session {
namespace {

std::vector<std::uint8_t> private_bytes(const transport::StaticKeyPair& keys) {
    return {keys.private_key().begin(), keys.private_key().end()};
}

std::string to_hex(std::span<const std::uint8_t> bytes) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string hex;
    for (const std::uint8_t b : bytes) {
        hex.push_back(kDigits[b >> 4]);
        hex.push_back(kDigits[b & 0x0F]);
    }
    return hex;
}

// 秘密鍵と公開鍵が、生のバイト列でも 16 進数でもログに含まれないことを確かめる。
// 先頭 8 バイトだけでも出ていれば漏れとみなす。
void expect_keys_not_logged(const common::FakeLogger& logger,
                            const transport::StaticKeyPair& keys) {
    const auto priv = keys.private_key();
    const auto pub = keys.public_key();
    const std::vector<std::string> needles = {
        to_hex(priv.first(8)),
        to_hex(std::span<const std::uint8_t>{pub}.first(8)),
        std::string(reinterpret_cast<const char*>(priv.data()), 8),
        std::string(reinterpret_cast<const char*>(pub.data()), 8),
    };
    for (const auto& entry : logger.entries()) {
        for (const auto& needle : needles) {
            EXPECT_EQ(entry.message.find(needle), std::string::npos) << entry.message;
        }
    }
}

struct OwnerCase {
    StaticKeyOwner owner;
    SecretSlot slot;
    SecretSlot other_slot;
};

class StaticKeyLoaderTest : public ::testing::TestWithParam<OwnerCase> {
protected:
    [[nodiscard]] common::Result<transport::StaticKeyPair, transport::TransportError> load() {
        return load_static_keys(secrets_, GetParam().owner, logger_);
    }

    FakeSecretStore secrets_;
    common::FakeLogger logger_;
};

TEST_P(StaticKeyLoaderTest, CreatesAndSavesKeyOnFirstStart) {
    auto keys = load();
    ASSERT_TRUE(keys);
    EXPECT_EQ(secrets_.stored(GetParam().slot), private_bytes(keys.value()));
}

TEST_P(StaticKeyLoaderTest, SavesOnlyIntoItsOwnSlot) {
    auto keys = load();
    ASSERT_TRUE(keys);
    // 親機と子機の鍵は別の種類に保存し、同じ PC で両方を使っても取り違えない。
    EXPECT_FALSE(secrets_.stored(GetParam().other_slot).has_value());
}

TEST_P(StaticKeyLoaderTest, ReusesSavedKeyAcrossStarts) {
    auto first = load();
    ASSERT_TRUE(first);
    auto second = load();
    ASSERT_TRUE(second);
    // 再起動しても公開鍵が変わらない。親機は招待と再接続で同じ親機と確かめられ、子機は親機から
    // 同じ出演者の鍵として見える。
    EXPECT_EQ(second.value().public_key(), first.value().public_key());
    EXPECT_EQ(secrets_.save_count(), 1);
}

TEST_P(StaticKeyLoaderTest, RecreatesKeyWhenSavedValueIsCorrupted) {
    secrets_.fail_load(SecretError::kCorrupted);
    auto keys = load();
    ASSERT_TRUE(keys);
    EXPECT_EQ(secrets_.save_count(), 1);
}

TEST_P(StaticKeyLoaderTest, RecreatesKeyWhenSavedValueHasWrongLength) {
    secrets_.put(GetParam().slot, std::vector<std::uint8_t>(5, 1));
    auto keys = load();
    ASSERT_TRUE(keys);
    EXPECT_EQ(secrets_.stored(GetParam().slot), private_bytes(keys.value()));
}

TEST_P(StaticKeyLoaderTest, DoesNotOverwriteSavedKeyWhenLoadFailsWithIoError) {
    const std::vector<std::uint8_t> saved(transport::kPrivateKeyBytes, 9);
    secrets_.put(GetParam().slot, saved);
    secrets_.fail_load(SecretError::kIoError);

    auto keys = load();

    ASSERT_TRUE(keys);
    EXPECT_EQ(secrets_.save_count(), 0);
    EXPECT_EQ(secrets_.stored(GetParam().slot), saved);
}

TEST_P(StaticKeyLoaderTest, KeepsRunningWhenSaveFails) {
    secrets_.fail_save(SecretError::kIoError);
    auto keys = load();
    EXPECT_TRUE(keys);
}

TEST_P(StaticKeyLoaderTest, DoesNotLogKeyWhenCreating) {
    auto keys = load();
    ASSERT_TRUE(keys);
    EXPECT_FALSE(logger_.entries().empty());
    expect_keys_not_logged(logger_, keys.value());
}

TEST_P(StaticKeyLoaderTest, DoesNotLogKeyWhenReusingOrRecreating) {
    auto first = load();
    ASSERT_TRUE(first);
    auto reused = load();
    ASSERT_TRUE(reused);
    expect_keys_not_logged(logger_, reused.value());

    secrets_.put(GetParam().slot, std::vector<std::uint8_t>(5, 1));
    auto recreated = load();
    ASSERT_TRUE(recreated);
    expect_keys_not_logged(logger_, recreated.value());
}

INSTANTIATE_TEST_SUITE_P(
    Owners, StaticKeyLoaderTest,
    ::testing::Values(OwnerCase{StaticKeyOwner::kHost, SecretSlot::kHostStaticKey,
                                SecretSlot::kClientStaticKey},
                      OwnerCase{StaticKeyOwner::kClient, SecretSlot::kClientStaticKey,
                                SecretSlot::kHostStaticKey}),
    [](const ::testing::TestParamInfo<OwnerCase>& info) {
        return info.param.owner == StaticKeyOwner::kHost ? "Host" : "Client";
    });

}  // namespace
}  // namespace vocroz::session
