// SPDX-License-Identifier: AGPL-3.0-only
//
// 招待コードと親機の鍵の指紋の値型と、招待・招待 URL・vocroz:// の引数のパース。
// 出演者が貼り付けた文字列や、ブラウザから渡された URL は信頼できない外部入力なので、
// ここで形式を検証し、内側には正規化済みの InviteCode と HostKeyFingerprint
// だけを渡す（docs/adr/0006-invite-url-scheme.md、docs/adr/0054-invite-host-key-fingerprint.md）。
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "vocroz/common/result.h"
#include "vocroz/session/identifiers.h"
#include "vocroz/transport/transport_error.h"

namespace vocroz::session {

/// 招待コードの文字数（区切りのハイフンを除く）。ランデブーサーバーの定義と同じ
/// （infra/rendezvous/internal/invite/code.go）。
inline constexpr std::size_t kInviteCodeLength = 10;

/// 親機の鍵の指紋の文字数（Crockford Base32、区切りのハイフンを除く）。
/// 指紋（128 bit）の先頭 125 bit を 5 bit ずつ 25 文字にする
/// （docs/adr/0054-invite-host-key-fingerprint.md）。
inline constexpr std::size_t kHostKeyFingerprintLength = 25;

/// 招待の文字列が正しくない理由。
enum class InviteParseError {
    kInvalidFormat,  ///< 招待コードとしても、招待 URL としても読めない
    /// 招待コードとしては読めるが、親機の鍵の指紋がない（指紋のない旧形式の招待 URL や、
    /// 招待コードだけの入力）。ランデブーサーバーを信頼しないと親機を確かめられないので受け付けない。
    kMissingFingerprint,
};

struct Invite;

/// 正規化済みの招待コード（Crockford Base32 の大文字 10 文字、ハイフンなし）。
/// parse_invite() か parse_invite_code() を通した値だけが入る。
class InviteCode {
public:
    /// 正規化した形（例: "ABCDE12345"）を返す。ランデブーサーバーへ送るときに使う。
    [[nodiscard]] const std::string& normalized() const noexcept {
        return value_;
    }

    /// 人に見せる形（例: "ABCDE-12345"）を返す。
    [[nodiscard]] std::string display() const;

    friend bool operator==(const InviteCode&, const InviteCode&) = default;

private:
    friend common::Result<InviteCode, InviteParseError> parse_invite_code(std::string_view text);
    friend common::Result<Invite, InviteParseError> parse_invite(std::string_view text);

    explicit InviteCode(std::string value) : value_(std::move(value)) {}

    std::string value_;
};

/// 親機の静的公開鍵の指紋（Crockford Base32 の大文字 25 文字、ハイフンなし）。
/// of() で公開鍵から作るか、parse_invite() で招待から読んだ値だけが入る。
/// 指紋は秘密ではない（公開鍵から誰でも計算できる）が、招待コードと同じ文字列に並ぶので、
/// ログには招待全体を書かない。
class HostKeyFingerprint {
public:
    /// 公開鍵の指紋を計算する。
    /// @param key 親機の静的公開鍵
    /// @return 指紋。暗号ライブラリを初期化できなければ kCryptoUnavailable
    /// スレッド安全性: どのスレッドからも呼び出し可能（状態を持たない）。
    [[nodiscard]] static common::Result<HostKeyFingerprint, transport::TransportError> of(
        const HostPublicKey& key);

    /// 正規化した形（25 文字）を返す。
    [[nodiscard]] const std::string& normalized() const noexcept {
        return value_;
    }

    /// 公開鍵がこの指紋と一致するかを返す。
    /// @param key 照合する公開鍵（ランデブーサーバーの解決の応答で受け取ったもの）
    /// @return 一致すれば true。指紋を計算できなければ
    /// false（一致しないものとして扱い、接続しない） スレッド安全性:
    /// どのスレッドからも呼び出し可能（状態を持たない）。
    [[nodiscard]] bool matches(const HostPublicKey& key) const;

    friend bool operator==(const HostKeyFingerprint&, const HostKeyFingerprint&) = default;

private:
    friend common::Result<Invite, InviteParseError> parse_invite(std::string_view text);

    explicit HostKeyFingerprint(std::string value) : value_(std::move(value)) {}

    std::string value_;
};

/// 検証済みの招待。招待コード（ランデブーサーバーで解決する）と、親機の鍵の指紋
/// （解決の応答の公開鍵を照合する）の組。
struct Invite {
    InviteCode code;
    HostKeyFingerprint host_key_fingerprint;

    /// 人に見せる形（例: "ABCDE-12345-FFFFF-FFFFF-FFFFF-FFFFF-FFFFF"）を返す。
    /// 招待 URL のフラグメントと、/join のページでコピーする文字列はこの形にする。
    [[nodiscard]] std::string display() const;

    friend bool operator==(const Invite&, const Invite&) = default;
};

/// 人が入力した招待コード（指紋を除く 10 文字）を正規化して検証する。
/// 大文字小文字、ハイフン、空白の違いを無視し、O を 0、I と L を 1 として読む（Crockford Base32
/// の規則。ランデブーサーバーの ParseCode と同じ）。
/// ランデブーサーバーの応答の検証に使う。出演者の入力には parse_invite() を使う。
/// @param text 招待コードの文字列（例: "abcde-12345"）
/// @return 正規化した招待コード。形式が正しくなければ kInvalidFormat
/// スレッド安全性: どのスレッドからも呼び出し可能（状態を持たない）。
[[nodiscard]] common::Result<InviteCode, InviteParseError> parse_invite_code(std::string_view text);

/// 出演者が貼り付けた招待か、URL スキームで渡された引数を、招待コードと親機の鍵の指紋に変換する。
/// 受け付ける形は次の 3 つ。どれも、招待コードと指紋を続けた 35 文字（ハイフンと空白は無視する）
/// を持つ。
/// - 招待（例: "ABCDE-12345-FFFFF-FFFFF-FFFFF-FFFFF-FFFFF"）
/// - 招待 URL（例: "https://vocroz.example/join#ABCDE-12345-FFFFF-FFFFF-FFFFF-FFFFF-FFFFF"）
/// - URL スキーム（例: "vocroz://join?code=ABCDE-12345-FFFFF-..."）。join 以外の操作は受け付けず、
///   code 以外のクエリは無視する
/// 前後の空白は無視する。
/// @param text 招待の文字列
/// @return 招待。指紋のない招待コードだけなら kMissingFingerprint、どの形でもなければ
///         kInvalidFormat
/// スレッド安全性: どのスレッドからも呼び出し可能（状態を持たない）。
[[nodiscard]] common::Result<Invite, InviteParseError> parse_invite(std::string_view text);

/// 招待 URL（https://<ランデブーサーバー>/join#<表示用の招待>）を組み立てる。
/// @param base_url ランデブーサーバーの URL（例: "https://vocroz.example"）。末尾の / は無視する
/// @param invite   招待コードと親機の鍵の指紋
/// @return 招待 URL
/// スレッド安全性: どのスレッドからも呼び出し可能（状態を持たない）。
[[nodiscard]] std::string make_invite_url(std::string_view base_url, const Invite& invite);

}  // namespace vocroz::session
