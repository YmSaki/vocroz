// SPDX-License-Identifier: AGPL-3.0-only
//
// ManifestVerifier（署名と形式の検証）の単体テスト。

#include "vocroz/update/manifest_verifier.h"

#include <chrono>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "manifest_test_support.h"

namespace vocroz::update {
namespace {

using testing::make_key_pair;
using testing::manifest_body;
using testing::sign_manifest;

const std::string kSha(64, 'a');

ManifestError error_of(const ManifestResult& result) {
    EXPECT_TRUE(std::holds_alternative<ManifestError>(result));
    return std::holds_alternative<ManifestError>(result) ? std::get<ManifestError>(result)
                                                         : ManifestError::kMalformed;
}

class ManifestVerifierTest : public ::testing::Test {
protected:
    testing::TestKeyPair key_ = make_key_pair(0x11);
    ManifestVerifier verifier_{key_.public_key};
};

TEST_F(ManifestVerifierTest, AcceptsSignedManifestAndExposesFields) {
    const auto result =
        verifier_.verify(sign_manifest(manifest_body("0.1.0-alpha.2", kSha, 1234, "VOCROZ"), key_));
    ASSERT_TRUE(std::holds_alternative<UpdateManifest>(result));
    const auto& manifest = std::get<UpdateManifest>(result);
    EXPECT_EQ(to_string(manifest.version), "0.1.0-alpha.2");
    EXPECT_EQ(manifest.package_url, "https://example.invalid/pkg.zip");
    EXPECT_EQ(manifest.package_size, 1234U);
    EXPECT_EQ(manifest.package_sha256[0], 0xAA);
    EXPECT_EQ(manifest.publisher, "VOCROZ");
    using namespace std::chrono;
    EXPECT_EQ(manifest.expires, sys_days{2027y / January / 11});
}

TEST_F(ManifestVerifierTest, AcceptsManifestSignedByReleaseTool) {
    // tools/release（Go の crypto/ed25519）がシード 0x00〜0x1f の鍵で署名した値。
    // C++ と Go で署名対象のバイト列の解釈が一致していることを確かめる。
    const auto public_key =
        parse_public_key_hex("03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8");
    ASSERT_TRUE(public_key.has_value());
    const std::string text =
        "format=2\nproduct=vocroz\nversion=0.1.0-alpha.2\n"
        "url=https://example.invalid/vocroz-0.1.0-alpha.2.zip\n"
        "sha256=abababababababababababababababababababababababababababababababab\n"
        "size=1234\npublisher=\nexpires=2027-01-11T00:00:00Z\n"
        "signature=654f841033300ffdd074a4f1360943c3e5cca59f5ae6a6d9eb1906b0f5c4ecd9"
        "14403c000c0c7a29ef1c00cf60e96547de2b67d576de96b0a5341dc39142040d\n";
    EXPECT_TRUE(std::holds_alternative<UpdateManifest>(ManifestVerifier{public_key}.verify(text)));
}

// tools/release（Go の crypto/ed25519）が署名した値。現用の鍵はシード 0x00〜0x1f、予備の鍵は
// シード 0x20〜0x3f から作った。tools/release/manifest_test.go が同じ値を確かめる。
constexpr std::string_view kGoCurrentPublicKey =
    "03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8";
constexpr std::string_view kGoBackupPublicKey =
    "29acbae141bccaf0b22e1a94d34d0bc7361e526d0bfe12c89794bc9322966dd7";
constexpr std::string_view kGoManifestBody =
    "format=2\nproduct=vocroz\nversion=0.1.0-alpha.2\n"
    "url=https://example.invalid/vocroz-0.1.0-alpha.2.zip\n"
    "sha256=abababababababababababababababababababababababababababababababab\n"
    "size=1234\npublisher=\nexpires=2027-01-11T00:00:00Z\n";
constexpr std::string_view kGoSignedByBackupKey =
    "signature=a08738db7d2337a36e9b0997ac1be3dc7b3230ac90dac4ebb75e6f005d6892a6"
    "3d0817fe3f14ab7624cebcc198c62a5e320aadb24b742c9e8bc70963a8566703\n";

TEST_F(ManifestVerifierTest, AcceptsManifestSignedByReleaseToolWithBackupKey) {
    // 現用の鍵を失ったり漏らしたりした後に、予備の鍵で署名したマニフェストで更新を届けられる
    // ことを、署名する側（Go）と同じ値で確かめる（docs/adr/0065-update-signing-key-rotation.md）。
    const std::string text = std::string{kGoManifestBody} + std::string{kGoSignedByBackupKey};
    const ManifestVerifier both{parse_trusted_keys(kGoCurrentPublicKey, kGoBackupPublicKey)};
    EXPECT_TRUE(std::holds_alternative<UpdateManifest>(both.verify(text)));
    // 予備を埋め込まないビルドは、予備の鍵の署名を受け付けない。
    const ManifestVerifier current_only{parse_trusted_keys(kGoCurrentPublicKey, "")};
    EXPECT_EQ(error_of(current_only.verify(text)), ManifestError::kBadSignature);
}

TEST(ManifestVerifierKeySetTest, AcceptsManifestSignedByEitherCurrentOrBackupKey) {
    const auto current = make_key_pair(0x11);
    const auto backup = make_key_pair(0x33);
    const ManifestVerifier verifier{std::vector{current.public_key, backup.public_key}};
    const std::string body = manifest_body("1.0.0", kSha, 1);
    EXPECT_TRUE(
        std::holds_alternative<UpdateManifest>(verifier.verify(sign_manifest(body, current))));
    EXPECT_TRUE(
        std::holds_alternative<UpdateManifest>(verifier.verify(sign_manifest(body, backup))));
}

TEST(ManifestVerifierKeySetTest, RejectsManifestSignedByKeyOutsideTheSet) {
    const auto current = make_key_pair(0x11);
    const auto backup = make_key_pair(0x33);
    const auto other = make_key_pair(0x22);
    const ManifestVerifier verifier{std::vector{current.public_key, backup.public_key}};
    EXPECT_EQ(error_of(verifier.verify(sign_manifest(manifest_body("1.0.0", kSha, 1), other))),
              ManifestError::kBadSignature);
}

TEST(ManifestVerifierKeySetTest, TamperedBodyIsRejectedUnderEveryKey) {
    // 鍵を複数試しても、改ざんした本文がどれかの鍵で通ることはない。
    const auto current = make_key_pair(0x11);
    const auto backup = make_key_pair(0x33);
    const ManifestVerifier verifier{std::vector{current.public_key, backup.public_key}};
    std::string text = sign_manifest(manifest_body("1.0.0", kSha, 1234), backup);
    text.replace(text.find("size=1234"), 9, "size=1235");
    EXPECT_EQ(error_of(verifier.verify(text)), ManifestError::kBadSignature);
}

TEST(ManifestVerifierKeySetTest, RejectsEverythingWithEmptyKeySet) {
    const auto key = make_key_pair(0x11);
    const ManifestVerifier verifier{std::vector<Ed25519PublicKey>{}};
    EXPECT_EQ(error_of(verifier.verify(sign_manifest(manifest_body("1.0.0", kSha, 1), key))),
              ManifestError::kNoPublicKey);
}

TEST_F(ManifestVerifierTest, RejectsEverythingWithoutEmbeddedKey) {
    const ManifestVerifier no_key{std::nullopt};
    EXPECT_EQ(error_of(no_key.verify(sign_manifest(manifest_body("1.0.0", kSha, 1), key_))),
              ManifestError::kNoPublicKey);
}

TEST_F(ManifestVerifierTest, RejectsTamperedBody) {
    std::string text = sign_manifest(manifest_body("1.0.0", kSha, 1234), key_);
    text.replace(text.find("size=1234"), 9, "size=1235");
    EXPECT_EQ(error_of(verifier_.verify(text)), ManifestError::kBadSignature);
}

TEST_F(ManifestVerifierTest, RejectsManifestSignedByAnotherKey) {
    const auto other = make_key_pair(0x22);
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(manifest_body("1.0.0", kSha, 1), other))),
              ManifestError::kBadSignature);
}

TEST_F(ManifestVerifierTest, RejectsTrailingDataAfterSignature) {
    const std::string text = sign_manifest(manifest_body("1.0.0", kSha, 1), key_) + "extra\n";
    EXPECT_EQ(error_of(verifier_.verify(text)), ManifestError::kMalformed);
}

TEST_F(ManifestVerifierTest, RejectsMissingOrMalformedSignatureLine) {
    EXPECT_EQ(error_of(verifier_.verify(manifest_body("1.0.0", kSha, 1))),
              ManifestError::kMalformed);
    EXPECT_EQ(error_of(verifier_.verify(manifest_body("1.0.0", kSha, 1) + "signature=zz\n")),
              ManifestError::kMalformed);
    EXPECT_EQ(error_of(verifier_.verify("")), ManifestError::kMalformed);
}

TEST_F(ManifestVerifierTest, RejectsReorderedKeysEvenWhenSigned) {
    const std::string body =
        "product=vocroz\nformat=2\nversion=1.0.0\nurl=https://e.invalid/p\n"
        "sha256=" +
        kSha + "\nsize=1\npublisher=\nexpires=2027-01-11T00:00:00Z\n";
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(body, key_))), ManifestError::kMalformed);
}

TEST_F(ManifestVerifierTest, RejectsCarriageReturnInBody) {
    std::string body = manifest_body("1.0.0", kSha, 1);
    body.insert(body.find('\n'), "\r");
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(body, key_))), ManifestError::kMalformed);
}

TEST_F(ManifestVerifierTest, RejectsUnsupportedFormatAndOtherProduct) {
    std::string body = manifest_body("1.0.0", kSha, 1);
    body.replace(0, 8, "format=3");
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(body, key_))),
              ManifestError::kUnsupportedFormat);

    body = manifest_body("1.0.0", kSha, 1);
    body.replace(body.find("vocroz"), 6, "other!");
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(body, key_))), ManifestError::kWrongProduct);
}

TEST_F(ManifestVerifierTest, RejectsFormatOneWithoutExpires) {
    // 有効期限のない旧形式は、過去の正規のマニフェストとして freeze 攻撃に使えるので受け付けない。
    const std::string body =
        "format=1\nproduct=vocroz\nversion=1.0.0\nurl=https://e.invalid/p\n"
        "sha256=" +
        kSha + "\nsize=1\npublisher=\n";
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(body, key_))), ManifestError::kMalformed);

    std::string with_expires = manifest_body("1.0.0", kSha, 1);
    with_expires.replace(0, 8, "format=1");
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(with_expires, key_))),
              ManifestError::kUnsupportedFormat);
}

TEST_F(ManifestVerifierTest, ReadsExpiresWithSecondPrecision) {
    const auto result = verifier_.verify(sign_manifest(
        manifest_body("1.0.0", kSha, 1, "", "https://e.invalid/p", "2028-02-29T23:59:59Z"), key_));
    ASSERT_TRUE(std::holds_alternative<UpdateManifest>(result));
    using namespace std::chrono;
    EXPECT_EQ(std::get<UpdateManifest>(result).expires,
              sys_days{2028y / February / 29} + hours{23} + minutes{59} + seconds{59});
}

TEST_F(ManifestVerifierTest, RejectsMalformedExpires) {
    // 署名する側と読む側の解釈を一致させるため、"YYYY-MM-DDTHH:MM:SSZ" 以外の表記は拒否する。
    for (const std::string_view expires :
         {"", "2027-01-11", "2027-01-11T00:00:00", "2027-01-11T00:00:00+09:00",
          "2027-01-11T00:00:00.5Z", "2027-01-11t00:00:00z", "2027-1-11T00:00:00Z",
          "2027-13-01T00:00:00Z", "2027-02-29T00:00:00Z", "2027-01-11T24:00:00Z",
          "2027-01-11T00:60:00Z", "2027-01-11T00:00:60Z", "+027-01-11T00:00:00Z",
          "2027-01-11 00:00:00Z"}) {
        const auto body = manifest_body("1.0.0", kSha, 1, "", "https://e.invalid/p", expires);
        EXPECT_EQ(error_of(verifier_.verify(sign_manifest(body, key_))),
                  ManifestError::kInvalidField)
            << expires;
    }
}

TEST_F(ManifestVerifierTest, RejectsPlainHttpUrl) {
    const auto body = manifest_body("1.0.0", kSha, 1, "", "http://example.invalid/pkg.zip");
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(body, key_))), ManifestError::kInsecureUrl);
}

TEST_F(ManifestVerifierTest, RejectsInvalidFields) {
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(manifest_body("1.0", kSha, 1), key_))),
              ManifestError::kInvalidField);
    EXPECT_EQ(error_of(verifier_.verify(
                  sign_manifest(manifest_body("1.0.0", std::string(64, 'A'), 1), key_))),
              ManifestError::kInvalidField);
    std::string body = manifest_body("1.0.0", kSha, 1);
    body.replace(body.find("size=1"), 6, "size=01");
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(body, key_))), ManifestError::kInvalidField);
}

TEST_F(ManifestVerifierTest, RejectsEmptyOrOversizedPackage) {
    EXPECT_EQ(error_of(verifier_.verify(sign_manifest(manifest_body("1.0.0", kSha, 0), key_))),
              ManifestError::kTooLarge);
    const std::uint64_t too_large = 512ULL * 1024ULL * 1024ULL + 1ULL;
    EXPECT_EQ(
        error_of(verifier_.verify(sign_manifest(manifest_body("1.0.0", kSha, too_large), key_))),
        ManifestError::kTooLarge);
}

TEST(ParsePublicKeyHexTest, AcceptsOnly64LowercaseHexDigits) {
    EXPECT_TRUE(parse_public_key_hex(std::string(64, 'f')).has_value());
    EXPECT_FALSE(parse_public_key_hex("").has_value());
    EXPECT_FALSE(parse_public_key_hex(std::string(63, 'f')).has_value());
    EXPECT_FALSE(parse_public_key_hex(std::string(64, 'F')).has_value());
}

TEST(ParseTrustedKeysTest, UsesOnlyCurrentKeyWhenBackupIsEmpty) {
    const auto keys = parse_trusted_keys(kGoCurrentPublicKey, "");
    ASSERT_EQ(keys.size(), 1U);
    EXPECT_EQ(keys[0], parse_public_key_hex(kGoCurrentPublicKey));
}

TEST(ParseTrustedKeysTest, ReturnsCurrentThenBackup) {
    const auto keys = parse_trusted_keys(kGoCurrentPublicKey, kGoBackupPublicKey);
    ASSERT_EQ(keys.size(), 2U);
    EXPECT_EQ(keys[0], parse_public_key_hex(kGoCurrentPublicKey));
    EXPECT_EQ(keys[1], parse_public_key_hex(kGoBackupPublicKey));
}

TEST(ParseTrustedKeysTest, TrustsNothingWhenAnyGivenKeyIsInvalid) {
    // 現用の鍵がなければ、予備があっても何も信頼しない（今までの 1 つの鍵のときと同じ）。
    EXPECT_TRUE(parse_trusted_keys("", kGoBackupPublicKey).empty());
    EXPECT_TRUE(parse_trusted_keys(std::string(64, 'F'), kGoBackupPublicKey).empty());
    // 予備を入れたつもりで打ち間違えたビルドを、予備のないまま配らない。
    EXPECT_TRUE(parse_trusted_keys(kGoCurrentPublicKey, std::string(63, 'f')).empty());
    // 現用と同じ鍵を予備にしても、切り替えの手段にならない。
    EXPECT_TRUE(parse_trusted_keys(kGoCurrentPublicKey, kGoCurrentPublicKey).empty());
}

}  // namespace
}  // namespace vocroz::update
