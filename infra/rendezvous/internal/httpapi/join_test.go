// SPDX-License-Identifier: AGPL-3.0-only

package httpapi

import (
	"net/http"
	"net/http/httptest"
	"regexp"
	"strings"
	"testing"
)

func TestJoinPageEmbedsDownloadLinkAndSecurityHeaders(t *testing.T) {
	rec := httptest.NewRecorder()
	newTestMux().ServeHTTP(rec, httptest.NewRequest(http.MethodGet, "/join", nil))

	if rec.Code != http.StatusOK {
		t.Fatalf("status = %d", rec.Code)
	}
	body := rec.Body.String()
	if !strings.Contains(body, `href="https://example.com/download"`) || !strings.Contains(body, `src="/join/join.js"`) {
		t.Fatalf("page does not link the download URL and script:\n%s", body)
	}
	for _, h := range []string{"Content-Security-Policy", "Referrer-Policy", "X-Content-Type-Options"} {
		if rec.Header().Get(h) == "" {
			t.Fatalf("missing %s header", h)
		}
	}
}

func TestJoinAssetsAreServed(t *testing.T) {
	for path, contentType := range map[string]string{"/join/join.js": "javascript", "/join/join.css": "text/css"} {
		rec := httptest.NewRecorder()
		newTestMux().ServeHTTP(rec, httptest.NewRequest(http.MethodGet, path, nil))
		if rec.Code != http.StatusOK || !strings.Contains(rec.Header().Get("Content-Type"), contentType) {
			t.Fatalf("GET %s = %d %q", path, rec.Code, rec.Header().Get("Content-Type"))
		}
	}
}

func TestJoinPageEscapesDownloadURL(t *testing.T) {
	page := newJoinPage(`javascript:alert("x")`)
	if strings.Contains(string(page.html), "javascript:alert") {
		t.Fatal("unsafe download URL was embedded as is")
	}
}

// join.js が招待コードに続く親機の鍵の指紋ごとフラグメントを vocroz:// へ引き継ぐことを、
// スクリプトのパターンを Go の正規表現で読んで確かめる（docs/adr/0054-invite-host-key-fingerprint.md）。
func TestJoinScriptAcceptsInvitesWithTheHostKeyFingerprint(t *testing.T) {
	script, err := staticFiles.ReadFile("static/join.js")
	if err != nil {
		t.Fatal(err)
	}
	found := regexp.MustCompile(`const codePattern = /(.+)/;`).FindSubmatch(script)
	if found == nil {
		t.Fatal("codePattern was not found in join.js")
	}
	pattern := regexp.MustCompile(string(found[1]))
	for _, invite := range []string{
		"ABCDE-12345-HV1EB-G480K-HBQ9Y-T4ATF-4QY32",
		"abcde12345hv1ebg480khbq9yt4atf4qy32",
		"ABCDE-12345",
	} {
		if !pattern.MatchString(invite) {
			t.Errorf("codePattern rejects %q", invite)
		}
	}
	for _, invite := range []string{"", "ABCDE", "ABCDE-12345\"><script>", strings.Repeat("A", 49)} {
		if pattern.MatchString(invite) {
			t.Errorf("codePattern accepts %q", invite)
		}
	}
}
