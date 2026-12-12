// SPDX-License-Identifier: AGPL-3.0-only
//
// 招待コード、親機の鍵の指紋、招待 URL、vocroz:// の引数のパースのテスト。

#include "vocroz/session/invite_code.h"

#include <string>

#include <gtest/gtest.h>

namespace vocroz::session {
namespace {

// テストで使う親機の鍵と、その指紋（kFingerprint）。
HostPublicKey host_key() {
    HostPublicKey key{};
    for (std::size_t i = 0; i < key.size(); ++i) {
        key[i] = static_cast<std::uint8_t>(i);
    }
    return key;
}

// host_key() の指紋。BLAKE2b の値（transport の KeyFingerprintTest と同じ）の先頭 125 bit を
// Crockford Base32 にしたもの。配布済みの招待 URL が版の更新で読めなくならないよう固定する。
constexpr std::string_view kFingerprint = "HV1EBG480KHBQ9YT4ATF4QY32";
constexpr std::string_view kDisplayFingerprint = "HV1EB-G480K-HBQ9Y-T4ATF-4QY32";

std::string normalized(std::string_view text) {
    const auto invite = parse_invite(text);
    return invite ? invite.value().code.normalized() + "/" +
                        invite.value().host_key_fingerprint.normalized()
                  : std::string{"<invalid>"};
}

std::string expected(std::string_view code) {
    return std::string{code} + "/" + std::string{kFingerprint};
}

std::string with_fingerprint(std::string_view code) {
    return std::string{code} + "-" + std::string{kDisplayFingerprint};
}

TEST(InviteCodeTest, ComputesTheFingerprintOfTheHostKey) {
    const auto fingerprint = HostKeyFingerprint::of(host_key());
    ASSERT_TRUE(fingerprint);
    EXPECT_EQ(fingerprint.value().normalized(), kFingerprint);
    EXPECT_TRUE(fingerprint.value().matches(host_key()));
    auto other = host_key();
    other[31] ^= 0x01;
    EXPECT_FALSE(fingerprint.value().matches(other));
}

TEST(InviteCodeTest, NormalizesCaseHyphensAndConfusableLetters) {
    // ランデブーサーバー（infra/rendezvous/internal/invite/code.go）と同じ規則で吸収する。
    EXPECT_EQ(normalized(with_fingerprint("abcde-12345")), expected("ABCDE12345"));
    EXPECT_EQ(normalized("ABCDE 12345 " + std::string{kFingerprint}), expected("ABCDE12345"));
    EXPECT_EQ(normalized(with_fingerprint("OIL00-abcde")), expected("01100ABCDE"));
    // 指紋も同じ規則で読む。
    EXPECT_EQ(normalized("abcde12345hv1ebg48okhbq9yt4atf4qy32"), expected("ABCDE12345"));
}

TEST(InviteCodeTest, DisplaysGroupsOfFive) {
    const auto code = parse_invite_code("abcde12345");
    ASSERT_TRUE(code);
    EXPECT_EQ(code.value().display(), "ABCDE-12345");
    const auto invite = parse_invite(with_fingerprint("abcde12345"));
    ASSERT_TRUE(invite);
    EXPECT_EQ(invite.value().display(), with_fingerprint("ABCDE-12345"));
}

TEST(InviteCodeTest, RejectsWrongLengthAndLettersOutsideCrockfordBase32) {
    EXPECT_FALSE(parse_invite(with_fingerprint("ABCDE-1234")));
    EXPECT_FALSE(parse_invite(with_fingerprint("ABCDE-123456")));
    EXPECT_FALSE(parse_invite(with_fingerprint("ABCDE-1234U")));
    EXPECT_FALSE(parse_invite(""));
    EXPECT_FALSE(parse_invite(with_fingerprint("ＡBCDE-12345")));  // 全角文字
    EXPECT_EQ(parse_invite("ABCDE-1234").error(), InviteParseError::kInvalidFormat);
    EXPECT_FALSE(parse_invite_code(with_fingerprint("ABCDE-12345")));
}

TEST(InviteCodeTest, RejectsACodeWithoutTheFingerprintAsUnverifiable) {
    // 指紋のない招待コードと旧形式の招待 URL は、形式の誤りと区別して拒否する。
    EXPECT_EQ(parse_invite("ABCDE-12345").error(), InviteParseError::kMissingFingerprint);
    EXPECT_EQ(parse_invite("https://vocroz.example/join#ABCDE-12345").error(),
              InviteParseError::kMissingFingerprint);
    EXPECT_EQ(parse_invite("vocroz://join?code=ABCDE-12345").error(),
              InviteParseError::kMissingFingerprint);
    // 指紋が欠けていたり余分だったりするものは形式の誤り。
    EXPECT_EQ(parse_invite("ABCDE-12345-HV1EB").error(), InviteParseError::kInvalidFormat);
    EXPECT_EQ(parse_invite(with_fingerprint("ABCDE-12345") + "0").error(),
              InviteParseError::kInvalidFormat);
}

TEST(InviteCodeTest, ReadsTheInviteFromTheFragmentOfAnInviteUrl) {
    EXPECT_EQ(normalized("https://vocroz.example/join#" + with_fingerprint("ABCDE-12345")),
              expected("ABCDE12345"));
    EXPECT_EQ(
        normalized("  HTTPS://vocroz.example/join/#" + with_fingerprint("abcde-12345") + "\n"),
        expected("ABCDE12345"));
    EXPECT_EQ(
        normalized("https://vocroz.example/join#ABCDE%2D12345%2D" + std::string{kFingerprint}),
        expected("ABCDE12345"));
}

TEST(InviteCodeTest, RejectsInviteUrlsWithOtherPathsOrSchemes) {
    const auto invite = with_fingerprint("ABCDE-12345");
    EXPECT_FALSE(parse_invite("https://vocroz.example/other#" + invite));
    EXPECT_FALSE(parse_invite("https://vocroz.example/join?code=" + invite));
    EXPECT_FALSE(parse_invite("http://vocroz.example/join#" + invite));
    EXPECT_FALSE(parse_invite("https:///join#" + invite));
    EXPECT_FALSE(parse_invite("https://vocroz.example/join#ABCDE%2"));
}

TEST(InviteCodeTest, AcceptsOnlyTheJoinActionOfTheUrlScheme) {
    const auto invite = with_fingerprint("ABCDE-12345");
    EXPECT_EQ(normalized("vocroz://join?code=" + invite), expected("ABCDE12345"));
    EXPECT_EQ(normalized("vocroz://join/?lang=ja&code=" + with_fingerprint("abcde-12345")),
              expected("ABCDE12345"));
    EXPECT_FALSE(parse_invite("vocroz://update?code=" + invite));
    EXPECT_FALSE(parse_invite("vocroz://join"));
    EXPECT_FALSE(parse_invite("vocroz://join?token=" + invite));
}

TEST(InviteCodeTest, RejectsOverlongInput) {
    EXPECT_FALSE(parse_invite(std::string(4096, 'A')));
}

TEST(InviteCodeTest, BuildsTheInviteUrlWithTheCodeAndFingerprintInTheFragment) {
    const auto code = parse_invite_code("ABCDE12345");
    const auto fingerprint = HostKeyFingerprint::of(host_key());
    ASSERT_TRUE(code);
    ASSERT_TRUE(fingerprint);
    const Invite invite{code.value(), fingerprint.value()};
    EXPECT_EQ(make_invite_url("https://vocroz.example/", invite),
              "https://vocroz.example/join#" + with_fingerprint("ABCDE-12345"));
    // 組み立てた URL はそのまま読み戻せる。
    const auto read_back = parse_invite(make_invite_url("https://vocroz.example", invite));
    ASSERT_TRUE(read_back);
    EXPECT_EQ(read_back.value(), invite);
}

}  // namespace
}  // namespace vocroz::session
