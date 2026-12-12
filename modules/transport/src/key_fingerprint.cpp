// SPDX-License-Identifier: AGPL-3.0-only
//
// 静的公開鍵の指紋の計算。

#include "vocroz/transport/key_fingerprint.h"

#include <sodium.h>

#include "detail/crypto_utils.h"

namespace vocroz::transport {
namespace {

// BLAKE2b のパーソナライズ（16 バイト）。値を変えると、配布済みの招待 URL の指紋がすべて
// 一致しなくなるので変えない。形式を変えるときは末尾の版を上げ、ADR を書く。
constexpr unsigned char kPersonal[crypto_generichash_blake2b_PERSONALBYTES] = {
    'V', 'O', 'C', 'R', 'O', 'Z', '-', 'H', 'O', 'S', 'T', 'K', 'E', 'Y', '-', '1'};

}  // namespace

common::Result<KeyFingerprint, TransportError> static_key_fingerprint(
    const PublicKey& public_key) noexcept {
    if (!detail::ensure_crypto_initialized()) {
        return common::make_unexpected(TransportError::kCryptoUnavailable);
    }
    KeyFingerprint fingerprint{};
    if (crypto_generichash_blake2b_salt_personal(fingerprint.data(), fingerprint.size(),
                                                 public_key.data(), public_key.size(), nullptr, 0,
                                                 nullptr, kPersonal) != 0) {
        return common::make_unexpected(TransportError::kCryptoUnavailable);
    }
    return fingerprint;
}

}  // namespace vocroz::transport
