// SPDX-License-Identifier: AGPL-3.0-only
//
// 更新マニフェストの信頼境界。署名（Ed25519）を確かめてから形式を検証し、
// 検証済みの UpdateManifest に変換する。形式は docs/adr/0013-installer-and-updater.md、
// 信頼する公開鍵の組（現用と予備）は docs/adr/0065-update-signing-key-rotation.md。
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

#include "vocroz/update/update_manifest.h"

namespace vocroz::update {

/// Ed25519 の公開鍵（32 バイト）。
using Ed25519PublicKey = std::array<std::uint8_t, 32>;

/// マニフェストを拒否した理由。
enum class ManifestError {
    /// 信頼する公開鍵が 1 つもない。鍵のないビルドはどの更新も受け付けない（フェイルセーフ）。
    kNoPublicKey,
    /// 行の数、キーの順序、署名の行の形式が正しくない。
    kMalformed,
    /// 署名がどの信頼する鍵とも一致しない（改ざん、または別の鍵での署名）。
    kBadSignature,
    /// format が対応していない値。
    kUnsupportedFormat,
    /// product が VOCROZ ではない。
    kWrongProduct,
    /// version、sha256、size、expires のいずれかの形式が正しくない。
    kInvalidField,
    /// url が https:// ではない。
    kInsecureUrl,
    /// size が上限を超えている。
    kTooLarge,
};

/// 検証の結果。成功なら検証済みのマニフェスト、失敗なら拒否の理由。
using ManifestResult = std::variant<UpdateManifest, ManifestError>;

/// 署名付きの更新マニフェストを検証する。
/// 有効期限（UpdateManifest::expires）は読むだけで、期限切れかどうかは判断しない。判断は
/// 時刻を持つ UpdateChecker が行う。--apply でステージング済みのマニフェストを読み直すときに、
/// 確認から適用までに期限が過ぎても適用できるようにするため。
class ManifestVerifier {
public:
    /// 1 つの公開鍵だけを信頼する。
    /// @param public_key 埋め込まれた公開鍵。std::nullopt なら verify() は常に kNoPublicKey
    /// を返す。
    explicit ManifestVerifier(std::optional<Ed25519PublicKey> public_key);

    /// 複数の公開鍵（現用と予備）を信頼する。どれか 1 つの鍵で署名が一致すれば受け付ける。
    /// 現用の鍵を失ったり漏らしたりしたときに、予備の鍵で署名した更新を再インストールなしで
    /// 届けるため（docs/adr/0065-update-signing-key-rotation.md）。
    /// @param trusted_keys 信頼する公開鍵。空なら verify() は常に kNoPublicKey を返す。
    explicit ManifestVerifier(std::vector<Ed25519PublicKey> trusted_keys);

    /// マニフェストのテキストを検証する。署名を先に確かめ、署名が正しいものだけ中身を読む。
    /// 署名のないデータをパースしないことで、パーサーの攻撃面を鍵の持ち主にだけ限るため。
    /// @param text ダウンロードしたマニフェスト全体
    /// @return 検証済みのマニフェストか、拒否の理由。コントロールスレッドから呼ぶ。
    ///         状態を持たないので、どのスレッドから呼んでもよい。
    [[nodiscard]] ManifestResult verify(std::string_view text) const;

private:
    std::vector<Ed25519PublicKey> trusted_keys_;
};

/// ビルド時に埋め込む公開鍵の 16 進数表記（64 桁の小文字）を変換する。
/// @return 形式が正しければ鍵。空文字列や不正な形式なら std::nullopt（更新を受け付けない）。
[[nodiscard]] std::optional<Ed25519PublicKey> parse_public_key_hex(std::string_view hex);

/// ビルド時に埋め込む現用と予備の公開鍵（16 進数表記）から、信頼する鍵の組を作る。
/// @param current_hex 現用の公開鍵。形式が正しくなければ、予備に関わらず空の組を返す
///        （どの更新も受け付けない。今までの 1 つの鍵のときと同じフェイルセーフ）。
/// @param backup_hex 予備の公開鍵。空文字列なら現用の鍵だけを信頼する。空でなく形式が正しく
///        ないとき、または現用と同じ鍵のときは空の組を返す。予備を入れたつもりのビルドが、
///        予備を持たないまま配られて切り替えの手段を失うのを避けるため。
/// @return 信頼する鍵の組（現用、予備の順）。
[[nodiscard]] std::vector<Ed25519PublicKey> parse_trusted_keys(std::string_view current_hex,
                                                               std::string_view backup_hex);

}  // namespace vocroz::update
