// SPDX-License-Identifier: AGPL-3.0-only
//
// 静的公開鍵の指紋。親機の公開鍵の指紋を招待 URL に入れ、子機がランデブーサーバーから受け取った
// 公開鍵と照合して、乗っ取られたサーバーによる親機のなりすましを防ぐ
// （docs/adr/0054-invite-host-key-fingerprint.md）。
// ハッシュは libsodium で計算し、公開ヘッダーには型を出さない（AGENTS.md 4.2）。
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "vocroz/common/result.h"
#include "vocroz/transport/static_key_pair.h"
#include "vocroz/transport/transport_error.h"

namespace vocroz::transport {

/// 指紋のバイト数（128 bit）。2 つ目の原像を作るには 2^128 回程度の計算が要り、
/// 公開鍵を作り直して同じ指紋を探すことは現実的にできない。
inline constexpr std::size_t kKeyFingerprintBytes = 16;

/// 静的公開鍵の指紋。
using KeyFingerprint = std::array<std::uint8_t, kKeyFingerprintBytes>;

/// 静的公開鍵の指紋を計算する。
/// BLAKE2b（出力 16 バイト）に、VOCROZ の親機の鍵の指紋であることを表すパーソナライズを付けて
/// 計算する。ほかの用途のハッシュと値が重ならないようにするため。
/// @param public_key 静的公開鍵
/// @return 指紋。暗号ライブラリを初期化できなければ kCryptoUnavailable
/// スレッド安全性: どのスレッドからも呼び出し可能（状態を持たない）。
[[nodiscard]] common::Result<KeyFingerprint, TransportError> static_key_fingerprint(
    const PublicKey& public_key) noexcept;

}  // namespace vocroz::transport
