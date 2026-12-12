// SPDX-License-Identifier: AGPL-3.0-only
//
// static_key_loader.h の実装。

#include "vocroz/session/static_key_loader.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace vocroz::session {
namespace {

// ログの文言。鍵の値は入れない。持ち主ごとに文言を分け、親機と子機のどちらの鍵かをログで見分ける。
struct KeyMessages {
    SecretSlot slot;
    std::string_view save_failed;
    std::string_view invalid;
    std::string_view created;
    std::string_view unreadable;
    std::string_view io_error;
};

[[nodiscard]] KeyMessages messages_for(StaticKeyOwner owner) noexcept {
    switch (owner) {
        case StaticKeyOwner::kHost:
            return {.slot = SecretSlot::kHostStaticKey,
                    .save_failed = "親機の鍵を保存できませんでした。次の起動では別の鍵になります",
                    .invalid = "保存した親機の鍵が不正なため、作り直します",
                    .created = "親機の鍵を新しく作ります",
                    .unreadable = "保存した親機の鍵を読めないため、作り直します",
                    .io_error = "親機の鍵を読み込めないため、この起動だけの鍵を使います"};
        case StaticKeyOwner::kClient:
            return {.slot = SecretSlot::kClientStaticKey,
                    .save_failed = "子機の鍵を保存できませんでした。次の起動では別の鍵になります",
                    .invalid = "保存した子機の鍵が不正なため、作り直します",
                    .created = "子機の鍵を新しく作ります",
                    .unreadable = "保存した子機の鍵を読めないため、作り直します",
                    .io_error = "子機の鍵を読み込めないため、この起動だけの鍵を使います"};
    }
    return messages_for(StaticKeyOwner::kHost);
}

// 平文の秘密鍵をゼロで上書きする。volatile を通して、使われないメモリへの書き込みとして
// 最適化で消されないようにする。
void wipe(std::vector<std::uint8_t>& bytes) noexcept {
    volatile std::uint8_t* data = bytes.data();
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        data[i] = 0;
    }
}

[[nodiscard]] common::Result<transport::StaticKeyPair, transport::TransportError> create_and_save(
    SecretStore& secrets, const KeyMessages& messages, common::Logger& logger) {
    auto keys = transport::StaticKeyPair::generate();
    if (!keys) {
        return keys;
    }
    if (const auto saved = secrets.save(messages.slot, keys.value().private_key()); !saved) {
        logger.log(common::LogLevel::kWarning, messages.save_failed);
    }
    return keys;
}

}  // namespace

common::Result<transport::StaticKeyPair, transport::TransportError> load_static_keys(
    SecretStore& secrets, StaticKeyOwner owner, common::Logger& logger) {
    const KeyMessages messages = messages_for(owner);
    auto loaded = secrets.load(messages.slot);
    if (loaded) {
        auto keys = transport::StaticKeyPair::from_private_key(loaded.value());
        wipe(loaded.value());
        if (keys || keys.error() != transport::TransportError::kInvalidKey) {
            return keys;
        }
        logger.log(common::LogLevel::kWarning, messages.invalid);
        return create_and_save(secrets, messages, logger);
    }
    switch (loaded.error()) {
        case SecretError::kNotFound:
            logger.log(common::LogLevel::kInfo, messages.created);
            return create_and_save(secrets, messages, logger);
        case SecretError::kCorrupted:
            logger.log(common::LogLevel::kWarning, messages.unreadable);
            return create_and_save(secrets, messages, logger);
        case SecretError::kIoError:
            // 一時的な失敗かもしれないので、保存した鍵を上書きしない。
            logger.log(common::LogLevel::kWarning, messages.io_error);
            return transport::StaticKeyPair::generate();
    }
    return transport::StaticKeyPair::generate();
}

}  // namespace vocroz::session
