// SPDX-License-Identifier: AGPL-3.0-only

package httpapi

import (
	"bytes"
	"crypto/rand"
	"encoding/json"
	"fmt"
	"net/http"
	"net/http/httptest"
	"net/netip"
	"testing"
	"time"

	"github.com/YmSaki/vocroz/infra/rendezvous/internal/invite"
	"github.com/YmSaki/vocroz/infra/rendezvous/internal/ratelimit"
)

// fakeClock は進めた分だけ進む時計。レート制限のテストを実時間に依存させないため。
type fakeClock struct{ t time.Time }

func (c *fakeClock) now() time.Time          { return c.t }
func (c *fakeClock) advance(d time.Duration) { c.t = c.t.Add(d) }

func newLimiter(t *testing.T, clock *fakeClock, limit string) *ratelimit.Limiter {
	t.Helper()
	l, err := ratelimit.ParseLimit(limit)
	if err != nil {
		t.Fatal(err)
	}
	lim, err := ratelimit.New(l, clock.now, 0)
	if err != nil {
		t.Fatal(err)
	}
	return lim
}

func newLimitedMux(t *testing.T, clock *fakeClock, trusted ...string) *http.ServeMux {
	t.Helper()
	cfg := Config{
		Invites:       invite.NewRegistry(clock.now, rand.Reader),
		DownloadURL:   "https://example.com/download",
		RegisterLimit: newLimiter(t, clock, "3/3m"),
		LookupLimit:   newLimiter(t, clock, "5/50s"),
	}
	for _, p := range trusted {
		cfg.TrustedProxies = append(cfg.TrustedProxies, netip.MustParsePrefix(p))
	}
	return NewMux(cfg)
}

// postFrom は remote から path に body を POST する。xff が空でなければ X-Forwarded-For に入れる。
func postFrom(t *testing.T, mux http.Handler, remote, path string, body any, xff ...string) *httptest.ResponseRecorder {
	t.Helper()
	var buf bytes.Buffer
	if err := json.NewEncoder(&buf).Encode(body); err != nil {
		t.Fatal(err)
	}
	req := httptest.NewRequest(http.MethodPost, path, &buf)
	req.RemoteAddr = remote
	for _, v := range xff {
		req.Header.Add("X-Forwarded-For", v)
	}
	rec := httptest.NewRecorder()
	mux.ServeHTTP(rec, req)
	return rec
}

func TestResolveBruteForceIsLimitedAndLegitimateUsersPass(t *testing.T) {
	clock := &fakeClock{t: time.Date(2026, 12, 1, 0, 0, 0, 0, time.UTC)}
	mux := newLimitedMux(t, clock)

	issued := decode[registerResponse](t, postFrom(t, mux, "192.0.2.10:5000", "/v1/invites", validRegisterRequest()))

	// 攻撃者は存在しない招待コードを次々に試す。上限（5 回）を超えると 429 になる。
	attacker := "198.51.100.7:40000"
	limitedCount := 0
	for i := 0; i < 100; i++ {
		guess := fmt.Sprintf("AAAAA%05d", i)
		rec := postFrom(t, mux, attacker, "/v1/invites/resolve", resolveRequest{Code: guess})
		switch rec.Code {
		case http.StatusNotFound, http.StatusBadRequest:
			if i >= 5 {
				t.Fatalf("guess %d was evaluated beyond the limit (status %d)", i, rec.Code)
			}
		case http.StatusTooManyRequests:
			limitedCount++
			if got := rec.Header().Get("Retry-After"); got != "10" {
				t.Fatalf("Retry-After = %q, want 10", got)
			}
			if got := decode[errorResponse](t, rec).Error; got != errRateLimited {
				t.Fatalf("error = %q", got)
			}
		default:
			t.Fatalf("guess %d status = %d, body %s", i, rec.Code, rec.Body)
		}
	}
	if limitedCount != 95 {
		t.Fatalf("limited %d guesses, want 95", limitedCount)
	}
	// 同じ /64 の別アドレスに変えても、同じ送信元として数える。
	ipv6 := []string{"[2001:db8:1:2::1]:1", "[2001:db8:1:2::2]:1", "[2001:db8:1:2::3]:1", "[2001:db8:1:2::4]:1", "[2001:db8:1:2::5]:1"}
	for _, remote := range ipv6 {
		_ = postFrom(t, mux, remote, "/v1/invites/resolve", resolveRequest{Code: "AAAAA00000"})
	}
	if rec := postFrom(t, mux, "[2001:db8:1:2::ffff]:1", "/v1/invites/resolve", resolveRequest{Code: "AAAAA00000"}); rec.Code != http.StatusTooManyRequests {
		t.Fatalf("rotated IPv6 address in the same /64 status = %d, want 429", rec.Code)
	}

	// 攻撃の最中でも、別の送信元の子機は招待を解決できる。
	if rec := postFrom(t, mux, "203.0.113.5:6000", "/v1/invites/resolve", resolveRequest{Code: issued.Code}); rec.Code != http.StatusOK {
		t.Fatalf("legitimate resolve status = %d, body %s", rec.Code, rec.Body)
	}
	// 攻撃者も、待てば 1 回ずつ試せるようになる（恒久的に締め出さない）。
	clock.advance(10 * time.Second)
	if rec := postFrom(t, mux, attacker, "/v1/invites/resolve", resolveRequest{Code: issued.Code}); rec.Code != http.StatusOK {
		t.Fatalf("resolve after waiting status = %d", rec.Code)
	}
}

func TestMassRegistrationIsLimited(t *testing.T) {
	clock := &fakeClock{t: time.Date(2026, 12, 1, 0, 0, 0, 0, time.UTC)}
	mux := newLimitedMux(t, clock)

	created := 0
	for i := 0; i < 50; i++ {
		rec := postFrom(t, mux, "198.51.100.7:40000", "/v1/invites", validRegisterRequest())
		switch rec.Code {
		case http.StatusCreated:
			created++
		case http.StatusTooManyRequests:
			if got := rec.Header().Get("Retry-After"); got != "60" {
				t.Fatalf("Retry-After = %q, want 60", got)
			}
		default:
			t.Fatalf("register status = %d", rec.Code)
		}
	}
	if created != 3 {
		t.Fatalf("created %d invites, want 3 (the burst)", created)
	}
	// 登録と解決は別に数えるので、登録を使い切っても自分の招待は失効できる。
	issued := decode[registerResponse](t, postFrom(t, mux, "192.0.2.10:5000", "/v1/invites", validRegisterRequest()))
	for i := 0; i < 3; i++ {
		_ = postFrom(t, mux, "192.0.2.10:5000", "/v1/invites", validRegisterRequest())
	}
	if rec := postFrom(t, mux, "192.0.2.10:5000", "/v1/invites/revoke", revokeRequest{Code: issued.Code, RevokeKey: issued.RevokeKey}); rec.Code != http.StatusNoContent {
		t.Fatalf("revoke status = %d", rec.Code)
	}
}

func TestHealthzAndJoinAreNotLimited(t *testing.T) {
	clock := &fakeClock{t: time.Date(2026, 12, 1, 0, 0, 0, 0, time.UTC)}
	mux := newLimitedMux(t, clock)
	for i := 0; i < 50; i++ {
		for _, path := range []string{"/healthz", "/join"} {
			rec := httptest.NewRecorder()
			mux.ServeHTTP(rec, httptest.NewRequest(http.MethodGet, path, nil))
			if rec.Code != http.StatusOK {
				t.Fatalf("GET %s status = %d", path, rec.Code)
			}
		}
	}
}

func TestForwardedForIsIgnoredFromUntrustedPeers(t *testing.T) {
	clock := &fakeClock{t: time.Date(2026, 12, 1, 0, 0, 0, 0, time.UTC)}
	mux := newLimitedMux(t, clock) // 信頼するプロキシなし

	// X-Forwarded-For を毎回変えても、接続元で数えるので制限を外せない。
	for i := 0; i < 5; i++ {
		_ = postFrom(t, mux, "198.51.100.7:1", "/v1/invites/resolve", resolveRequest{Code: "AAAAA00000"}, fmt.Sprintf("203.0.113.%d", i))
	}
	if rec := postFrom(t, mux, "198.51.100.7:1", "/v1/invites/resolve", resolveRequest{Code: "AAAAA00000"}, "203.0.113.99"); rec.Code != http.StatusTooManyRequests {
		t.Fatalf("status = %d, want 429", rec.Code)
	}
}

func TestClientAddr(t *testing.T) {
	trusted := []netip.Prefix{netip.MustParsePrefix("10.0.0.0/8"), netip.MustParsePrefix("2001:db8:ffff::/48")}
	cases := []struct {
		name   string
		remote string
		xff    []string
		want   string
	}{
		{"untrusted peer ignores header", "198.51.100.7:1", []string{"203.0.113.1"}, "198.51.100.7"},
		{"trusted peer without header", "10.0.0.1:1", nil, "10.0.0.1"},
		{"trusted peer uses rightmost untrusted hop", "10.0.0.1:1", []string{"1.1.1.1, 203.0.113.1, 10.0.0.2"}, "203.0.113.1"},
		{"multiple header lines keep order", "10.0.0.1:1", []string{"1.1.1.1", "203.0.113.1"}, "203.0.113.1"},
		{"hop with port", "10.0.0.1:1", []string{"[2001:db8::1]:443"}, "2001:db8::1"},
		{"mapped IPv4 peer", "[::ffff:10.0.0.1]:1", []string{"203.0.113.1"}, "203.0.113.1"},
		{"IPv6 trusted proxy", "[2001:db8:ffff::1]:1", []string{"192.0.2.3"}, "192.0.2.3"},
		{"malformed hop stops at the trusted proxy", "10.0.0.1:1", []string{"203.0.113.1, unknown"}, "10.0.0.1"},
		{"all hops trusted", "10.0.0.1:1", []string{"10.0.0.3, 10.0.0.2"}, "10.0.0.3"},
	}
	for _, c := range cases {
		t.Run(c.name, func(t *testing.T) {
			req := httptest.NewRequest(http.MethodPost, "/", nil)
			req.RemoteAddr = c.remote
			for _, v := range c.xff {
				req.Header.Add("X-Forwarded-For", v)
			}
			got, ok := clientAddr(req, trusted)
			if !ok || got != netip.MustParseAddr(c.want) {
				t.Fatalf("clientAddr = %v, %v; want %s", got, ok, c.want)
			}
		})
	}
}

func TestRetryAfterRoundsUp(t *testing.T) {
	for d, want := range map[time.Duration]string{0: "1", time.Millisecond: "1", time.Second: "1", 1500 * time.Millisecond: "2"} {
		if got := retryAfterSeconds(d); got != want {
			t.Errorf("retryAfterSeconds(%v) = %q, want %q", d, got, want)
		}
	}
}
