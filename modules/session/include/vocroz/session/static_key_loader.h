// SPDX-License-Identifier: AGPL-3.0-only
//
// Noise の静的鍵を、保存した秘密鍵から読み込むか、なければ作って保存する
// （docs/adr/0027-persistence.md）。親機と子機で同じ規則を使うので 1 か所に置く。
// 親機が再起動しても同じ鍵を使い続けるのは、招待トークンに入れた公開鍵の指紋と再接続で、子機が
// 同じ親機だと確かめるため。子機が同じ鍵を使い続けるのは、親機から見て同じ出演者が起動し直しても
// 鍵交換で確かめられた同じ公開鍵で現れるようにするため。
#pragma once

#include "vocroz/common/ports/logger.h"
#include "vocroz/common/result.h"
#include "vocroz/session/ports/secret_store.h"
#include "vocroz/transport/static_key_pair.h"
#include "vocroz/transport/transport_error.h"

namespace vocroz::session {

/// どちらの静的鍵か。保存先の種類（SecretSlot）とログの文言を決める。
enum class StaticKeyOwner {
    kHost,    ///< 親機（SecretSlot::kHostStaticKey）
    kClient,  ///< 子機（SecretSlot::kClientStaticKey）
};

/// 静的鍵を用意する。
/// - 保存した鍵があれば、それを使う
/// - ない（初回）か壊れている（kCorrupted、長さの不正）なら、作り直して保存する
/// - 読み込みが I/O の失敗なら、保存した鍵を上書きしないよう、この起動だけの鍵を作って保存しない
/// - 保存に失敗しても、作った鍵でこの起動は続ける（次の起動では別の鍵になる）
/// 読み込んだ平文は使い終えたらゼロで上書きする。鍵の値はログに出さない。
/// @param secrets 秘密情報の保存先
/// @param owner   親機の鍵か子機の鍵か
/// @param logger  鍵を作り直したときなどの記録先
/// @return 鍵ペア。暗号ライブラリを初期化できなければ kCryptoUnavailable
/// スレッド安全性: コントロールスレッドから起動時に 1 回呼ぶ。ファイル I/O でブロックする。
[[nodiscard]] common::Result<transport::StaticKeyPair, transport::TransportError> load_static_keys(
    SecretStore& secrets, StaticKeyOwner owner, common::Logger& logger);

}  // namespace vocroz::session
