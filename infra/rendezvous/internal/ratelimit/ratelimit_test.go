// SPDX-License-Identifier: AGPL-3.0-only

package ratelimit

import (
	"net/netip"
	"testing"
	"time"
)

// fakeClock は進めた分だけ進む時計。テストを実時間に依存させないため。
type fakeClock struct{ t time.Time }

func (c *fakeClock) now() time.Time          { return c.t }
func (c *fakeClock) advance(d time.Duration) { c.t = c.t.Add(d) }

func newTestLimiter(t *testing.T, limit Limit, maxKeys int) (*Limiter, *fakeClock) {
	t.Helper()
	clock := &fakeClock{t: time.Date(2026, 12, 1, 0, 0, 0, 0, time.UTC)}
	l, err := New(limit, clock.now, maxKeys)
	if err != nil {
		t.Fatal(err)
	}
	return l, clock
}

func TestParseLimit(t *testing.T) {
	l, err := ParseLimit("30/5m")
	if err != nil {
		t.Fatal(err)
	}
	if l != (Limit{Burst: 30, Period: 5 * time.Minute}) {
		t.Fatalf("ParseLimit = %+v", l)
	}
	if got := l.String(); got != "30/5m0s" {
		t.Fatalf("String = %q", got)
	}
	for _, s := range []string{"", "30", "30/", "/5m", "0/5m", "-1/5m", "30/0s", "30/-1m", "x/5m", "30/5", "2000000000/1ns"} {
		if _, err := ParseLimit(s); err == nil {
			t.Errorf("ParseLimit(%q) error = nil", s)
		}
	}
}

func TestKeyGroupsIPv6By64AndUnmapsIPv4(t *testing.T) {
	cases := []struct{ a, b string }{
		{"2001:db8:1:2:aaaa::1", "2001:db8:1:2:ffff::2"},
		{"::ffff:192.0.2.1", "192.0.2.1"},
		{"fe80::1%eth0", "fe80::2"},
	}
	for _, c := range cases {
		if Key(netip.MustParseAddr(c.a)) != Key(netip.MustParseAddr(c.b)) {
			t.Errorf("Key(%s) != Key(%s)", c.a, c.b)
		}
	}
	if Key(netip.MustParseAddr("2001:db8:1:2::1")) == Key(netip.MustParseAddr("2001:db8:1:3::1")) {
		t.Error("different /64 share a key")
	}
	if Key(netip.MustParseAddr("192.0.2.1")) == Key(netip.MustParseAddr("192.0.2.2")) {
		t.Error("different IPv4 addresses share a key")
	}
}

func TestAllowPermitsBurstThenRefillsAtSteadyRate(t *testing.T) {
	l, clock := newTestLimiter(t, Limit{Burst: 3, Period: 30 * time.Second}, 0)
	addr := netip.MustParseAddr("192.0.2.1")

	for i := 0; i < 3; i++ {
		if ok, _ := l.Allow(addr); !ok {
			t.Fatalf("request %d denied within burst", i)
		}
	}
	ok, wait := l.Allow(addr)
	if ok || wait != 10*time.Second {
		t.Fatalf("Allow after burst = %v, %v; want false, 10s", ok, wait)
	}
	// 拒んだ要求はトークンを消費しないので、待ち時間どおりに待てば通る。
	clock.advance(wait - time.Nanosecond)
	if ok, _ := l.Allow(addr); ok {
		t.Fatal("allowed before the retry time")
	}
	clock.advance(time.Nanosecond)
	if ok, _ := l.Allow(addr); !ok {
		t.Fatal("denied at the retry time")
	}
	if got := l.TakeDropped(); got != 2 {
		t.Fatalf("TakeDropped = %d, want 2", got)
	}
	if got := l.TakeDropped(); got != 0 {
		t.Fatalf("TakeDropped after take = %d, want 0", got)
	}
}

func TestAllowCountsSourcesSeparately(t *testing.T) {
	l, _ := newTestLimiter(t, Limit{Burst: 1, Period: time.Minute}, 0)
	if ok, _ := l.Allow(netip.MustParseAddr("192.0.2.1")); !ok {
		t.Fatal("first source denied")
	}
	if ok, _ := l.Allow(netip.MustParseAddr("192.0.2.2")); !ok {
		t.Fatal("second source denied by the first source's bucket")
	}
	// 同じ /64 の別アドレスは同じ送信元として数える。
	if ok, _ := l.Allow(netip.MustParseAddr("2001:db8::1")); !ok {
		t.Fatal("IPv6 source denied")
	}
	if ok, _ := l.Allow(netip.MustParseAddr("2001:db8::2")); ok {
		t.Fatal("another address in the same /64 was allowed")
	}
}

func TestSweepForgetsOnlyFullBuckets(t *testing.T) {
	l, clock := newTestLimiter(t, Limit{Burst: 2, Period: time.Minute}, 0)
	busy := netip.MustParseAddr("192.0.2.1")
	idle := netip.MustParseAddr("192.0.2.2")
	_, _ = l.Allow(idle)
	clock.advance(30 * time.Second)
	_, _ = l.Allow(busy)
	_, _ = l.Allow(busy)

	l.Sweep()
	if got := l.Len(); got != 1 {
		t.Fatalf("Len after sweep = %d, want 1 (only the busy source)", got)
	}
	// 忘れても満杯のバケットと同じ判定になるので、空のままの送信元は引き続き拒まれる。
	if ok, _ := l.Allow(busy); ok {
		t.Fatal("busy source allowed after sweep")
	}
	clock.advance(time.Minute)
	l.Sweep()
	if got := l.Len(); got != 0 {
		t.Fatalf("Len after refill = %d, want 0", got)
	}
}

func TestMemoryStaysBoundedUnderManySources(t *testing.T) {
	const maxKeys = 100
	l, clock := newTestLimiter(t, Limit{Burst: 2, Period: time.Minute}, maxKeys)

	// 偽装した送信元を大量に送られても、個別に数える数は上限を超えない。
	base := netip.MustParseAddr("10.0.0.0").As4()
	for i := 0; i < 10_000; i++ {
		a := base
		a[2], a[3] = byte(i>>8), byte(i)
		_, _ = l.Allow(netip.AddrFrom4(a))
	}
	if got := l.Len(); got > maxKeys+1 {
		t.Fatalf("Len = %d, want <= %d", got, maxKeys+1)
	}
	// 上限を超えた送信元は 1 つのバケットを共有するので、まとめて制限される。
	if ok, _ := l.Allow(netip.MustParseAddr("198.51.100.1")); ok {
		t.Fatal("new source beyond the key limit escaped the shared bucket")
	}
	// 回復すれば掃除で空き、新しい送信元を個別に数えられる。
	clock.advance(time.Minute)
	l.Sweep()
	if ok, _ := l.Allow(netip.MustParseAddr("198.51.100.1")); !ok {
		t.Fatal("new source denied after sweep")
	}
	if got := l.Len(); got != 1 {
		t.Fatalf("Len after sweep = %d, want 1", got)
	}
}
