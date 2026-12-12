// SPDX-License-Identifier: AGPL-3.0-only
//
// manifest_verifier.h の実装。Ed25519 の検証には libsodium を使う（暗号プリミティブを自作しない）。

#include "vocroz/update/manifest_verifier.h"

#include <algorithm>
#include <utility>

#include <sodium.h>

#include "detail/sodium_init.h"
#include "detail/text_utils.h"
#include "wire/manifest_codec.h"

namespace vocroz::update {

ManifestVerifier::ManifestVerifier(std::optional<Ed25519PublicKey> public_key) {
    if (public_key) {
        trusted_keys_.push_back(*public_key);
    }
}

ManifestVerifier::ManifestVerifier(std::vector<Ed25519PublicKey> trusted_keys)
    : trusted_keys_(std::move(trusted_keys)) {}

ManifestResult ManifestVerifier::verify(std::string_view text) const {
    if (trusted_keys_.empty()) {
        return ManifestError::kNoPublicKey;
    }
    const auto signed_text = wire::split_signed_manifest(text);
    if (!signed_text) {
        return ManifestError::kMalformed;
    }
    if (!detail::ensure_sodium_initialized()) {
        // 初期化できない環境では検証の正しさを保証できないので、署名不一致として拒否する。
        return ManifestError::kBadSignature;
    }
    const auto* body = reinterpret_cast<const unsigned char*>(signed_text->body.data());
    // マニフェストは鍵を名指ししないので、信頼する鍵を順に試す。鍵は高々 2 つで、検証は
    // コントロールスレッドで 1 回の確認に 1 度だけなので、試す回数は問題にならない。
    // 鍵を名指しする値を足さないのは、マニフェストの形式を変えずに、既存の署名ツールと
    // 手順をそのまま使うため（docs/adr/0065-update-signing-key-rotation.md）。
    const bool verified =
        std::any_of(trusted_keys_.begin(), trusted_keys_.end(), [&](const Ed25519PublicKey& key) {
            return crypto_sign_verify_detached(signed_text->signature.data(), body,
                                               signed_text->body.size(), key.data()) == 0;
        });
    if (!verified) {
        return ManifestError::kBadSignature;
    }
    return wire::decode_manifest_body(signed_text->body);
}

std::optional<Ed25519PublicKey> parse_public_key_hex(std::string_view hex) {
    Ed25519PublicKey key{};
    if (!detail::decode_lower_hex(hex, key)) {
        return std::nullopt;
    }
    return key;
}

std::vector<Ed25519PublicKey> parse_trusted_keys(std::string_view current_hex,
                                                 std::string_view backup_hex) {
    const auto current = parse_public_key_hex(current_hex);
    if (!current) {
        return {};
    }
    if (backup_hex.empty()) {
        return {*current};
    }
    const auto backup = parse_public_key_hex(backup_hex);
    if (!backup || *backup == *current) {
        return {};
    }
    return {*current, *backup};
}

}  // namespace vocroz::update
