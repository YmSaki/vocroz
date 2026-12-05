// SPDX-License-Identifier: AGPL-3.0-only

// 招待 API のレート制限と、送信元アドレスの取り方。
//
// 送信元は接続元のアドレスを使う。前段にリバースプロキシを置くときは、信頼するプロキシとして
// 指定した接続元からの要求に限り X-Forwarded-For を読む。指定していない接続元の X-Forwarded-For は、
// クライアントが自由に書けるので無視する（書き換えるだけで制限を外せてしまうため）。

package httpapi

import (
	"math"
	"net/http"
	"net/netip"
	"strconv"
	"strings"
	"time"

	"github.com/YmSaki/vocroz/infra/rendezvous/internal/ratelimit"
)

// errRateLimited は送信元ごとの上限を超えた要求に返すエラーコード。
const errRateLimited = "RATE_LIMITED"

// limited は送信元ごとに limiter で数え、上限を超えた要求に 429 と Retry-After を返すハンドラーを返す。
// limiter が nil なら制限しない。
func limited(limiter *ratelimit.Limiter, trusted []netip.Prefix, h http.HandlerFunc) http.HandlerFunc {
	if limiter == nil {
		return h
	}
	return func(w http.ResponseWriter, r *http.Request) {
		addr, ok := clientAddr(r, trusted)
		if !ok {
			// net/http のサーバーは常に接続元を入れるので、ここに来るのは構成の誤りだけ。
			// 送信元が分からない要求を制限なしで通さないように拒む。
			writeError(w, http.StatusInternalServerError, errInternal)
			return
		}
		if allowed, wait := limiter.Allow(addr); !allowed {
			w.Header().Set("Retry-After", retryAfterSeconds(wait))
			writeError(w, http.StatusTooManyRequests, errRateLimited)
			return
		}
		h(w, r)
	}
}

// retryAfterSeconds は Retry-After に入れる秒数（切り上げ、1 以上）を返す。
// 切り捨てると、その秒数で送り直したクライアントがまた拒まれるため。
func retryAfterSeconds(d time.Duration) string {
	s := int64(math.Ceil(d.Seconds()))
	if s < 1 {
		s = 1
	}
	return strconv.FormatInt(s, 10)
}

// clientAddr は要求の送信元アドレスを返す。
//
// 接続元が trusted に含まれるときだけ X-Forwarded-For を右（自分に近い側）から読み、
// trusted に含まれない最初のアドレスを送信元とする。左側はクライアントが書き足せるので、
// 信頼するプロキシが書いた右側だけを使う。形式の正しくない項目に当たったら、
// その手前（信頼するプロキシ）を送信元とする。偽装で別の送信元のふりをさせないため。
func clientAddr(r *http.Request, trusted []netip.Prefix) (netip.Addr, bool) {
	peer, err := netip.ParseAddrPort(r.RemoteAddr)
	if err != nil {
		return netip.Addr{}, false
	}
	addr := peer.Addr().Unmap()
	if !contains(trusted, addr) {
		return addr, true
	}
	hops := forwardedFor(r.Header.Values("X-Forwarded-For"))
	for i := len(hops) - 1; i >= 0; i-- {
		hop, ok := parseHop(hops[i])
		if !ok {
			return addr, true
		}
		addr = hop
		if !contains(trusted, addr) {
			return addr, true
		}
	}
	return addr, true
}

// forwardedFor は X-Forwarded-For のすべての値を、左から順の項目に分ける。
// 複数の行に分かれていても、1 行のコンマ区切りと同じ順に並べる（RFC 9110 のフィールドの結合と同じ）。
func forwardedFor(values []string) []string {
	var hops []string
	for _, v := range values {
		for _, h := range strings.Split(v, ",") {
			hops = append(hops, strings.TrimSpace(h))
		}
	}
	return hops
}

// parseHop は X-Forwarded-For の 1 項目を読む。ポート付き（"192.0.2.1:1234"、"[2001:db8::1]:1234"）も受け付ける。
func parseHop(s string) (netip.Addr, bool) {
	if a, err := netip.ParseAddr(s); err == nil {
		return a.Unmap(), true
	}
	if ap, err := netip.ParseAddrPort(s); err == nil {
		return ap.Addr().Unmap(), true
	}
	return netip.Addr{}, false
}

func contains(prefixes []netip.Prefix, addr netip.Addr) bool {
	for _, p := range prefixes {
		if p.Contains(addr) {
			return true
		}
	}
	return false
}
