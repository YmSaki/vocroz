// SPDX-License-Identifier: AGPL-3.0-only

// Package udpapi はランデブーサーバーの UDP 側の外部インターフェース。
//
// 1 つの UDP ポートで STUN Binding と独自のランデブーメッセージ（候補アドレスの交換と
// ホールパンチ開始の同期）を受け、パケットの先頭で振り分ける（STUN は Magic Cookie、
// ランデブーメッセージは "VRZ"）。どちらでもないパケットと不正なパケットには応答しない。
// 音声は扱わず、確立後の P2P 通信はこのサーバーを通らない。
package udpapi

import (
	"errors"
	"fmt"
	"net"
	"net/netip"

	"github.com/YmSaki/vocroz/infra/rendezvous/internal/ratelimit"
	"github.com/YmSaki/vocroz/infra/rendezvous/internal/signaling"
	"github.com/YmSaki/vocroz/infra/rendezvous/internal/stun"
)

// maxDatagram は受信バッファの大きさ。正しいメッセージはどれも 256 バイトに収まるが、
// 大きすぎるパケットを切り詰めて誤って受理しないように、一般的な MTU より大きくしておく。
const maxDatagram = 2048

// Datagram は送信するパケット。
type Datagram struct {
	To      netip.AddrPort
	Payload []byte
}

// Limits は送信元ごとの上限。nil の項目は制限しない。
type Limits struct {
	// Register はランデブーメッセージ（REGISTER）の上限。超えたパケットは捨て、REGISTERED も PUNCH も送らない。
	Register *ratelimit.Limiter
	// STUN は STUN Binding の上限。正規の NAT 越えにも使うので Register とは別に、緩めに数える。
	// 送信元を偽装したパケットでサーバーに第三者へ応答を送らせる（反射攻撃）ことも抑える。
	STUN *ratelimit.Limiter
}

// Handler は受信したパケットから送信するパケットを決める。ソケットを持たないので単体テストできる。
type Handler struct {
	table  *signaling.Table
	limits Limits
}

// NewHandler は table を使い、limits で送信元ごとに制限する Handler を返す。
func NewHandler(table *signaling.Table, limits Limits) *Handler {
	return &Handler{table: table, limits: limits}
}

// Handle は from から届いた pkt を処理し、送信するパケットを返す。応答しない場合は空を返す。
// 複数の goroutine から同時に呼び出してよい。
func (h *Handler) Handle(pkt []byte, from netip.AddrPort) []Datagram {
	// デュアルスタックのソケットでは IPv4 の送信元が IPv4 射影アドレスで届くので、IPv4 にそろえる。
	from = netip.AddrPortFrom(from.Addr().Unmap(), from.Port())
	switch {
	case stun.IsMessage(pkt):
		if !allow(h.limits.STUN, from) {
			return nil
		}
		if resp, ok := stun.Respond(pkt, from); ok {
			return []Datagram{{To: from, Payload: resp}}
		}
	case IsMessage(pkt):
		// 形式を検証する前に数える。不正なパケットを大量に送る送信元も同じ上限で抑えるため。
		if !allow(h.limits.Register, from) {
			return nil
		}
		return h.handleRegister(pkt, from)
	}
	return nil
}

// allow は limiter が nil なら常に true、そうでなければ from の送信元で 1 回数えた結果を返す。
// 拒むときは応答しない。UDP には 429 に当たる応答がなく、応答すると偽装した送信元への反射に使われるため。
func allow(limiter *ratelimit.Limiter, from netip.AddrPort) bool {
	if limiter == nil {
		return true
	}
	ok, _ := limiter.Allow(from.Addr())
	return ok
}

func (h *Handler) handleRegister(pkt []byte, from netip.AddrPort) []Datagram {
	req, err := ParseRegister(pkt)
	if err != nil {
		return nil
	}
	res, err := h.table.Register(signaling.Registration{
		RendezvousID: req.RendezvousID,
		PeerID:       req.PeerID,
		Role:         req.Role,
		Observed:     from,
		Local:        req.Candidates,
	})
	ack := Registered{TxID: req.TxID, Status: StatusOK, PeerPresent: res.PeerPresent, Reflexive: from}
	if errors.Is(err, signaling.ErrCapacity) {
		ack.Status = StatusCapacity
	}

	out := []Datagram{{To: from, Payload: ack.Append(nil)}}
	for _, intro := range res.Introductions {
		punch := Punch{
			RendezvousID: req.RendezvousID,
			PeerID:       intro.PeerID,
			PeerRole:     intro.PeerRole,
			Candidates:   intro.Candidates,
		}
		if intro.To == from {
			punch.TxID = req.TxID
		}
		out = append(out, Datagram{To: intro.To, Payload: punch.Append(nil)})
	}
	return out
}

// Serve は conn からパケットを受け、Handler の結果を送信する。conn が閉じられると nil を返す。
// 処理は短時間で終わるので、1 つの goroutine で順に処理する。
func Serve(conn *net.UDPConn, h *Handler) error {
	buf := make([]byte, maxDatagram)
	for {
		n, from, err := conn.ReadFromUDPAddrPort(buf)
		if err != nil {
			if errors.Is(err, net.ErrClosed) {
				return nil
			}
			return fmt.Errorf("udp read: %w", err)
		}
		if n == len(buf) {
			// バッファいっぱいのパケットは切り詰められている可能性があるので捨てる。
			continue
		}
		for _, d := range h.Handle(buf[:n], from) {
			// 送信の失敗（相手のネットワークの到達不能など）は個々のクライアントの問題なので、サーバーは止めない。
			_, _ = conn.WriteToUDPAddrPort(d.Payload, d.To)
		}
	}
}
