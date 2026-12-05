// SPDX-License-Identifier: AGPL-3.0-only

// Package ratelimit は送信元ごとのレート制限（トークンバケット）を扱うドメインのパッケージ。
//
// 招待コード（50 bit）の総当たりと、大量の登録や解決からランデブーサーバーを守る。
// 送信元は IPv4 ならアドレス、IPv6 なら /64 で数える。IPv6 では 1 つの回線に /64 以上が割り当てられ、
// その中のアドレスは利用者が自由に変えられるので、アドレス単位では制限にならないため。
//
// 時刻は注入するので、テストは実時間を待たずに決定的に動く。
// 送信元の取り方（X-Forwarded-For を信じるかどうかなど）は外部インターフェースのパッケージが決める。
package ratelimit

import (
	"errors"
	"fmt"
	"net/netip"
	"strconv"
	"strings"
	"sync"
	"time"
)

// DefaultMaxKeys は 1 つの Limiter が個別に数える送信元の数の上限の既定値。
// 1 件あたり 100 バイト程度なので、上限に達しても 1 つの Limiter で 10 MB 程度に収まる。
const DefaultMaxKeys = 100_000

// ipv6PrefixBits は IPv6 の送信元をまとめる長さ。家庭や事業所の回線には /64 以上が割り当てられるため。
const ipv6PrefixBits = 64

// overflowKey は送信元の数が上限に達したあとの新しい送信元をまとめて数えるキー。
// 実在の送信元の Key は /32 か /64 なので、長さ 0 のこのキーと衝突しない。
var overflowKey = netip.PrefixFrom(netip.IPv4Unspecified(), 0)

// Limit はトークンバケットの大きさと回復の速さ。Burst 回までは続けて通し、Period で Burst 回分回復する。
// 例: Burst=30、Period=5 分なら、30 回まで続けて通し、その後は 10 秒に 1 回通す。
type Limit struct {
	Burst  int
	Period time.Duration
}

// ParseLimit は "<回数>/<期間>"（例: "30/5m"）を Limit に変換する。期間は time.ParseDuration の形式。
func ParseLimit(s string) (Limit, error) {
	n, d, ok := strings.Cut(s, "/")
	if !ok {
		return Limit{}, fmt.Errorf("rate limit %q: want <count>/<duration>", s)
	}
	burst, err := strconv.Atoi(n)
	if err != nil {
		return Limit{}, fmt.Errorf("rate limit %q: %w", s, err)
	}
	period, err := time.ParseDuration(d)
	if err != nil {
		return Limit{}, fmt.Errorf("rate limit %q: %w", s, err)
	}
	l := Limit{Burst: burst, Period: period}
	if err := l.validate(); err != nil {
		return Limit{}, fmt.Errorf("rate limit %q: %w", s, err)
	}
	return l, nil
}

// String は ParseLimit が受け付ける形で Limit を表す。
func (l Limit) String() string {
	return strconv.Itoa(l.Burst) + "/" + l.Period.String()
}

func (l Limit) validate() error {
	if l.Burst <= 0 || l.Period <= 0 {
		return errors.New("count and duration must be positive")
	}
	if l.Period/time.Duration(l.Burst) <= 0 {
		return errors.New("count is too large for the duration")
	}
	return nil
}

// Key は送信元 addr を数える単位（IPv4 は /32、IPv6 は /64）を返す。
// IPv4 射影アドレスは IPv4 として扱う（デュアルスタックのソケットでは IPv4 の送信元がこの形で届くため）。
func Key(addr netip.Addr) netip.Prefix {
	addr = addr.Unmap().WithZone("")
	if addr.Is4() {
		return netip.PrefixFrom(addr, 32)
	}
	p, _ := addr.Prefix(ipv6PrefixBits)
	return p
}

// Limiter は送信元ごとのトークンバケット。複数の goroutine から同時に呼び出してよい。
//
// バケットは GCRA（Generic Cell Rate Algorithm）の形で、送信元ごとに「満杯に戻る時刻」だけを持つ。
// 満杯に戻った送信元は覚えておく必要がないので、Sweep で消す。
type Limiter struct {
	limit    Limit
	interval time.Duration // 1 回分が回復する時間
	maxKeys  int
	now      func() time.Time

	mu      sync.Mutex
	full    map[netip.Prefix]time.Time // 送信元ごとの、バケットが満杯に戻る時刻
	dropped uint64
}

// New は limit で数える Limiter を返す。now は現在時刻を返す関数（テストで差し替える）。
// maxKeys は個別に数える送信元の数の上限で、0 以下なら DefaultMaxKeys。
// 上限に達したあとの新しい送信元は、1 つのバケットをまとめて共有する。
// 上限で新しい送信元をすべて拒むと、偽装した送信元のパケットで正しい利用者まで締め出せてしまい、
// すべて通すと、多数のアドレスを持つ攻撃者に制限を外されてしまうため、その中間を取る。
func New(limit Limit, now func() time.Time, maxKeys int) (*Limiter, error) {
	if err := limit.validate(); err != nil {
		return nil, err
	}
	if maxKeys <= 0 {
		maxKeys = DefaultMaxKeys
	}
	return &Limiter{
		limit:    limit,
		interval: limit.Period / time.Duration(limit.Burst),
		maxKeys:  maxKeys,
		now:      now,
		full:     make(map[netip.Prefix]time.Time),
	}, nil
}

// Limit は l の上限を返す。
func (l *Limiter) Limit() Limit { return l.limit }

// Allow は送信元 addr の要求を 1 回通してよいかを返す。
// 通さない場合は、次に 1 回通せるようになるまでの時間も返す。通さなかった要求はトークンを消費しない。
func (l *Limiter) Allow(addr netip.Addr) (bool, time.Duration) {
	key := Key(addr)
	now := l.now()

	l.mu.Lock()
	defer l.mu.Unlock()

	full, ok := l.full[key]
	if !ok && len(l.full) >= l.maxKeys {
		key = overflowKey
		full, ok = l.full[key]
	}
	if !ok || full.Before(now) {
		full = now
	}
	// 満杯からの不足分が (Burst-1) 回分を超えると、この 1 回分を足せばバケットが空を下回る。
	next := full.Add(l.interval)
	if wait := next.Sub(now) - l.limit.Period; wait > 0 {
		l.dropped++
		return false, wait
	}
	l.full[key] = next
	return true, 0
}

// Sweep は満杯に戻った送信元を忘れる。満杯の送信元は覚えていなくても同じ判定になるので、
// 定期的に呼んで、一度だけ来た送信元でメモリが増え続けないようにする。
func (l *Limiter) Sweep() {
	now := l.now()
	l.mu.Lock()
	defer l.mu.Unlock()
	for key, full := range l.full {
		if !full.After(now) {
			delete(l.full, key)
		}
	}
}

// Len は個別に数えている送信元の数を返す。
func (l *Limiter) Len() int {
	l.mu.Lock()
	defer l.mu.Unlock()
	return len(l.full)
}

// TakeDropped は前回の呼び出しから通さなかった要求の数を返し、数え直す。
// 送信元のアドレスを残さずに、制限が働いていることをログで分かるようにするため。
func (l *Limiter) TakeDropped() uint64 {
	l.mu.Lock()
	defer l.mu.Unlock()
	n := l.dropped
	l.dropped = 0
	return n
}
