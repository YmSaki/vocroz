// SPDX-License-Identifier: AGPL-3.0-only
//
// マニフェストの組み立てと署名のテスト。

package main

import (
	"crypto/ed25519"
	"encoding/hex"
	"strings"
	"testing"
	"time"
)

// testSeed は modules/update/tests/manifest_verifier_test.cpp の kGoSignedManifest を
// 作ったときのシード（バイト 0x00〜0x1f）。C++ 側と同じ署名になることを確かめる。
func testSeed() []byte {
	seed := make([]byte, ed25519.SeedSize)
	for i := range seed {
		seed[i] = byte(i)
	}
	return seed
}

// testBackupSeed は modules/update/tests/manifest_verifier_test.cpp の kGoSignedByBackupKey を
// 作ったときの予備の鍵のシード（バイト 0x20〜0x3f）。予備の鍵で署名したマニフェストを C++ 側が
// 受け付けることを、同じ値で確かめる（docs/adr/0065-update-signing-key-rotation.md）。
func testBackupSeed() []byte {
	seed := make([]byte, ed25519.SeedSize)
	for i := range seed {
		seed[i] = byte(0x20 + i)
	}
	return seed
}

func testManifest() Manifest {
	return Manifest{
		Version: "0.1.0-alpha.2",
		URL:     "https://example.invalid/vocroz-0.1.0-alpha.2.zip",
		SHA256:  strings.Repeat("ab", 32),
		Size:    1234,
		Expires: time.Date(2027, time.January, 11, 0, 0, 0, 0, time.UTC),
	}
}

func TestBodyUsesFixedKeyOrder(t *testing.T) {
	body, err := testManifest().Body()
	if err != nil {
		t.Fatal(err)
	}
	want := "format=2\nproduct=vocroz\nversion=0.1.0-alpha.2\n" +
		"url=https://example.invalid/vocroz-0.1.0-alpha.2.zip\n" +
		"sha256=" + strings.Repeat("ab", 32) + "\nsize=1234\npublisher=\n" +
		"expires=2027-01-11T00:00:00Z\n"
	if body != want {
		t.Fatalf("body = %q, want %q", body, want)
	}
}

func TestBodyRejectsPlainHTTP(t *testing.T) {
	m := testManifest()
	m.URL = "http://example.invalid/x.zip"
	if _, err := m.Body(); err == nil {
		t.Fatal("http:// を受け付けた")
	}
}

func TestBodyRejectsNewlineInValue(t *testing.T) {
	m := testManifest()
	m.Publisher = "a\nsize=1"
	if _, err := m.Body(); err == nil {
		t.Fatal("改行を含む値を受け付けた")
	}
}

func TestBodyRequiresExpires(t *testing.T) {
	m := testManifest()
	m.Expires = time.Time{}
	if _, err := m.Body(); err == nil {
		t.Fatal("有効期限のないマニフェストを作った")
	}
}

func TestBodyWritesExpiresInUTCWithoutFraction(t *testing.T) {
	m := testManifest()
	m.Expires = time.Date(2027, time.January, 11, 9, 30, 15, 999, time.FixedZone("JST", 9*60*60))
	body, err := m.Body()
	if err != nil {
		t.Fatal(err)
	}
	if !strings.HasSuffix(body, "expires=2027-01-11T00:30:15Z\n") {
		t.Fatalf("expires の表記が違う: %q", body)
	}
}

func TestResolveExpiresDefaultsToThirtyDays(t *testing.T) {
	now := time.Date(2026, time.December, 12, 0, 0, 0, 0, time.UTC)
	got, err := resolveExpires(now, defaultValidDays, false, "")
	if err != nil {
		t.Fatal(err)
	}
	if want := now.Add(30 * 24 * time.Hour); !got.Equal(want) {
		t.Fatalf("expires = %v, want %v", got, want)
	}
}

func TestResolveExpiresRejectsOutOfRangeDays(t *testing.T) {
	now := time.Date(2026, time.December, 12, 0, 0, 0, 0, time.UTC)
	for _, days := range []int{0, -1, maxValidDays + 1} {
		if _, err := resolveExpires(now, days, true, ""); err == nil {
			t.Fatalf("-valid-days %d を受け付けた", days)
		}
	}
}

func TestResolveExpiresAcceptsExplicitTimeIncludingPast(t *testing.T) {
	now := time.Date(2026, time.December, 12, 0, 0, 0, 0, time.UTC)
	// 期限切れのマニフェストで拒否を確かめるため、過去の日時も作れる。
	got, err := resolveExpires(now, defaultValidDays, false, "2026-01-01T00:00:00Z")
	if err != nil {
		t.Fatal(err)
	}
	if want := time.Date(2026, time.January, 1, 0, 0, 0, 0, time.UTC); !got.Equal(want) {
		t.Fatalf("expires = %v, want %v", got, want)
	}
}

func TestResolveExpiresRejectsTooFarOrMalformedOrBothFlags(t *testing.T) {
	now := time.Date(2026, time.December, 12, 0, 0, 0, 0, time.UTC)
	if _, err := resolveExpires(now, defaultValidDays, false, "2027-12-31T00:00:00Z"); err == nil {
		t.Fatal("上限より先の期限を受け付けた")
	}
	if _, err := resolveExpires(now, defaultValidDays, false, "2027-01-01T00:00:00+09:00"); err == nil {
		t.Fatal("UTC 以外の表記を受け付けた")
	}
	if _, err := resolveExpires(now, 10, true, "2027-01-01T00:00:00Z"); err == nil {
		t.Fatal("-valid-days と -expires の同時指定を受け付けた")
	}
}

func TestSignAppendsVerifiableSignature(t *testing.T) {
	key := ed25519.NewKeyFromSeed(testSeed())
	body, err := testManifest().Body()
	if err != nil {
		t.Fatal(err)
	}
	signed := Sign(body, key)
	if !strings.HasPrefix(signed, body) || !strings.HasSuffix(signed, "\n") {
		t.Fatalf("署名の行の位置が正しくない: %q", signed)
	}
	if !ed25519.Verify(key.Public().(ed25519.PublicKey), []byte(body), signatureOf(t, signed)) {
		t.Fatal("署名を検証できない")
	}
	// Ed25519 は決定的なので、C++ のテストに埋め込んだ値と一致し続けることを確かめる。
	const want = "654f841033300ffdd074a4f1360943c3e5cca59f5ae6a6d9eb1906b0f5c4ecd9" +
		"14403c000c0c7a29ef1c00cf60e96547de2b67d576de96b0a5341dc39142040d"
	if !strings.HasSuffix(signed, "signature="+want+"\n") {
		t.Fatalf("C++ のテストベクターと署名が違う: %q", signed)
	}
}

func TestSignWithBackupKeyMatchesCppVector(t *testing.T) {
	key := ed25519.NewKeyFromSeed(testBackupSeed())
	body, err := testManifest().Body()
	if err != nil {
		t.Fatal(err)
	}
	// 鍵を切り替えても形式は変わらず、署名の行だけが変わる。C++ のテストに埋め込んだ値と
	// 一致し続けることを確かめる。
	const want = "a08738db7d2337a36e9b0997ac1be3dc7b3230ac90dac4ebb75e6f005d6892a6" +
		"3d0817fe3f14ab7624cebcc198c62a5e320aadb24b742c9e8bc70963a8566703"
	if signed := Sign(body, key); !strings.HasSuffix(signed, "signature="+want+"\n") {
		t.Fatalf("C++ のテストベクターと署名が違う: %q", signed)
	}
}

func TestPublicKeyHexMatchesCppVectors(t *testing.T) {
	// C++ のテストが parse_trusted_keys に渡す現用と予備の公開鍵。
	cases := []struct {
		seed []byte
		want string
	}{
		{testSeed(), "03a107bff3ce10be1d70dd18e74bc09967e4d6309ba50d5f1ddc8664125531b8"},
		{testBackupSeed(), "29acbae141bccaf0b22e1a94d34d0bc7361e526d0bfe12c89794bc9322966dd7"},
	}
	for _, c := range cases {
		if got := publicKeyHex(ed25519.NewKeyFromSeed(c.seed)); got != c.want {
			t.Fatalf("publicKeyHex = %s, want %s", got, c.want)
		}
	}
}

func signatureOf(t *testing.T, signed string) []byte {
	t.Helper()
	line := signed[strings.LastIndex(strings.TrimSuffix(signed, "\n"), "\n")+1:]
	sig, err := hex.DecodeString(strings.TrimSuffix(strings.TrimPrefix(line, "signature="), "\n"))
	if err != nil {
		t.Fatal(err)
	}
	return sig
}
