// SPDX-License-Identifier: AGPL-3.0-only

package udpapi

import (
	"net/netip"
	"testing"
	"time"

	"github.com/YmSaki/vocroz/infra/rendezvous/internal/ratelimit"
	"github.com/YmSaki/vocroz/infra/rendezvous/internal/signaling"
)

// fakeClock は進めた分だけ進む時計。レート制限のテストを実時間に依存させないため。
type fakeClock struct{ t time.Time }

func (c *fakeClock) now() time.Time          { return c.t }
func (c *fakeClock) advance(d time.Duration) { c.t = c.t.Add(d) }

func mustLimiter(t *testing.T, clock *fakeClock, burst int, period time.Duration) *ratelimit.Limiter {
	t.Helper()
	l, err := ratelimit.New(ratelimit.Limit{Burst: burst, Period: period}, clock.now, 0)
	if err != nil {
		t.Fatal(err)
	}
	return l
}

var stunBinding = []byte{0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}

func TestRegisterFloodIsDroppedAndOthersStillMeet(t *testing.T) {
	clock := &fakeClock{t: time.Date(2026, 12, 1, 0, 0, 0, 0, time.UTC)}
	h := NewHandler(signaling.NewTable(clock.now), Limits{
		Register: mustLimiter(t, clock, 10, 10*time.Second),
		STUN:     mustLimiter(t, clock, 100, 10*time.Second),
	})

	// 攻撃者は 1 つのアドレスから、ランダムなランデブー ID で REGISTER を大量に送る。
	attacker := netip.MustParseAddrPort("198.51.100.7:40000")
	answered := 0
	for i := 0; i < 1000; i++ {
		pkt := Register{RendezvousID: signaling.ID{byte(i), byte(i >> 8), 0xEE}, PeerID: signaling.ID{1}, Role: signaling.RoleHost}.Append(nil)
		if out := h.Handle(pkt, attacker); len(out) > 0 {
			answered++
		}
	}
	if answered != 10 {
		t.Fatalf("answered %d REGISTERs from one source, want 10 (the burst)", answered)
	}
	// 同じ /64 でアドレスを変えても制限を外せない。
	for i := 0; i < 20; i++ {
		from := netip.AddrPortFrom(netip.AddrFrom16([16]byte{0x20, 0x01, 0x0d, 0xb8, 15: byte(i)}), 1)
		h.Handle(Register{RendezvousID: signaling.ID{0xDD}, PeerID: signaling.ID{byte(i)}, Role: signaling.RoleClient}.Append(nil), from)
	}
	if got := h.limits.Register.TakeDropped(); got != 990+10 {
		t.Fatalf("dropped %d, want 1000", got)
	}

	// 正規の親機と子機は、別の送信元なので引き合わせられる（PUNCH が双方に届く）。
	host := netip.MustParseAddrPort("192.0.2.10:50000")
	client := netip.MustParseAddrPort("203.0.113.20:50001")
	id := signaling.ID{0x42}
	if out := h.Handle(Register{RendezvousID: id, PeerID: signaling.ID{0xA}, Role: signaling.RoleHost}.Append(nil), host); len(out) != 1 {
		t.Fatalf("host REGISTER = %d datagrams, want 1", len(out))
	}
	out := h.Handle(Register{RendezvousID: id, PeerID: signaling.ID{0xC}, Role: signaling.RoleClient}.Append(nil), client)
	if len(out) != 3 {
		t.Fatalf("client REGISTER = %d datagrams, want REGISTERED and 2 PUNCH", len(out))
	}

	// 攻撃者の STUN は別に数えるので、REGISTER を使い切っていても Binding には応答する。
	if out := h.Handle(stunBinding, attacker); len(out) != 1 {
		t.Fatalf("STUN after REGISTER flood = %d datagrams, want 1", len(out))
	}
	// 待てば REGISTER も再び受け付ける。
	clock.advance(time.Second)
	if out := h.Handle(Register{RendezvousID: signaling.ID{0x77}, PeerID: signaling.ID{1}, Role: signaling.RoleHost}.Append(nil), attacker); len(out) != 1 {
		t.Fatalf("REGISTER after waiting = %d datagrams, want 1", len(out))
	}
}

func TestStunFloodIsDropped(t *testing.T) {
	clock := &fakeClock{t: time.Date(2026, 12, 1, 0, 0, 0, 0, time.UTC)}
	h := NewHandler(signaling.NewTable(clock.now), Limits{STUN: mustLimiter(t, clock, 5, time.Second)})

	// 送信元を偽装した Binding で第三者（victim）に応答を浴びせようとしても、上限までしか応答しない。
	victim := netip.MustParseAddrPort("192.0.2.99:3478")
	answered := 0
	for i := 0; i < 100; i++ {
		if len(h.Handle(stunBinding, victim)) > 0 {
			answered++
		}
	}
	if answered != 5 {
		t.Fatalf("answered %d Binding requests, want 5", answered)
	}
	// REGISTER の上限がない（nil）ので、REGISTER は制限しない。
	for i := 0; i < 100; i++ {
		if out := h.Handle(Register{RendezvousID: signaling.ID{byte(i)}, PeerID: signaling.ID{1}, Role: signaling.RoleHost}.Append(nil), victim); len(out) == 0 {
			t.Fatalf("REGISTER %d dropped without a limit", i)
		}
	}
}
