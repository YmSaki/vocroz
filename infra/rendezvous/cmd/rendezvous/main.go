// SPDX-License-Identifier: AGPL-3.0-only

// Command rendezvous は VOCROZ のランデブーサーバー。エントリポイント兼コンポジションルート。
//
// 1 つの UDP ポートで STUN Binding と候補アドレスの交換を、HTTP(S) で招待 API と /join ページを提供する。
// 音声は通さず、メディア鍵も持たない。サーバーが止まっても確立済みのセッションは続く。
//
// 特定のホスティングに依存しないように、設定はコマンドライン引数だけで受け取り、状態はメモリにだけ置く。
// TLS は -tls-cert と -tls-key で自分で終端するか、前段のリバースプロキシに任せる。
package main

import (
	"context"
	"crypto/rand"
	"errors"
	"flag"
	"fmt"
	"log"
	"net"
	"net/http"
	"net/netip"
	"net/url"
	"os"
	"os/signal"
	"strings"
	"syscall"
	"time"

	"github.com/YmSaki/vocroz/infra/rendezvous/internal/httpapi"
	"github.com/YmSaki/vocroz/infra/rendezvous/internal/invite"
	"github.com/YmSaki/vocroz/infra/rendezvous/internal/ratelimit"
	"github.com/YmSaki/vocroz/infra/rendezvous/internal/signaling"
	"github.com/YmSaki/vocroz/infra/rendezvous/internal/udpapi"
)

const (
	// shutdownTimeout は終了シグナル受信後、処理中のリクエストを待つ上限。
	shutdownTimeout = 5 * time.Second

	// sweepInterval は期限切れの招待と登録を消す間隔。
	// 登録の保持時間（30 秒）と同じ程度にして、メモリに残る期限切れの登録を少なくする。
	sweepInterval = 30 * time.Second

	// defaultDownloadURL は /join ページのダウンロードリンクの既定値。
	defaultDownloadURL = "https://github.com/YmSaki/vocroz/releases/latest"
)

// 送信元ごとの上限の既定値（"<回数>/<期間>"。回数まで続けて通し、期間で回数分回復する）。
// 値の根拠は README.md の「レート制限」に書く。
const (
	// defaultRegisterLimit は招待の登録。親機は本番や練習のたびに 1 つ作り、期限（30 分）で作り直す。
	defaultRegisterLimit = "10/1h"
	// defaultLookupLimit は招待の解決と失効。同じ回線から複数の子機がそろって参加できる回数にし、
	// 招待コードの総当たりは 1 送信元あたり 10 秒に 1 回に抑える。
	defaultLookupLimit = "30/5m"
	// defaultUDPRegisterLimit は REGISTER。子機は接続できるまで 1 秒ごとに最長 10 秒送るので、
	// 同じ回線の子機 12 台分を続けて通し、その後も子機 2 台が送り続けられる速さで回復する。
	defaultUDPRegisterLimit = "120/1m"
	// defaultSTUNLimit は STUN Binding。正規の NAT 越えの調査（数回から数十回）を妨げないように緩くし、
	// 偽装した送信元への反射は 1 宛先あたり毎秒 5 回に抑える。
	defaultSTUNLimit = "300/1m"
)

// options はコマンドライン引数。
type options struct {
	httpAddr    string
	udpAddr     string
	tlsCert     string
	tlsKey      string
	downloadURL string

	registerLimit    ratelimit.Limit
	lookupLimit      ratelimit.Limit
	udpRegisterLimit ratelimit.Limit
	stunLimit        ratelimit.Limit
	trustedProxies   []netip.Prefix
}

func main() {
	opts, err := parseOptions(os.Args[1:])
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(2)
	}
	if err := run(opts); err != nil {
		log.Fatal(err)
	}
}

// parseOptions は引数を検証済みの options に変換する。
func parseOptions(args []string) (options, error) {
	var o options
	fs := flag.NewFlagSet("rendezvous", flag.ContinueOnError)
	fs.StringVar(&o.httpAddr, "http", ":8080", "HTTP(S) の待ち受けアドレス")
	fs.StringVar(&o.udpAddr, "udp", ":3478", "STUN とランデブーメッセージを受ける UDP のアドレス（3478 は STUN の標準ポート）")
	fs.StringVar(&o.tlsCert, "tls-cert", "", "TLS 証明書（PEM）のパス。指定すると HTTPS で待ち受ける")
	fs.StringVar(&o.tlsKey, "tls-key", "", "TLS 秘密鍵（PEM）のパス")
	fs.StringVar(&o.downloadURL, "download-url", defaultDownloadURL, "/join ページのダウンロードリンク")
	limitFlag(fs, &o.registerLimit, "limit-register", defaultRegisterLimit, "招待の登録の送信元ごとの上限（<回数>/<期間>）")
	limitFlag(fs, &o.lookupLimit, "limit-lookup", defaultLookupLimit, "招待の解決と失効の送信元ごとの上限（<回数>/<期間>）")
	limitFlag(fs, &o.udpRegisterLimit, "limit-udp-register", defaultUDPRegisterLimit, "UDP の REGISTER の送信元ごとの上限（<回数>/<期間>）")
	limitFlag(fs, &o.stunLimit, "limit-stun", defaultSTUNLimit, "STUN Binding の送信元ごとの上限（<回数>/<期間>）")
	fs.Func("trusted-proxies", "X-Forwarded-For を信じる前段のプロキシ（コンマ区切りのアドレスか CIDR）", func(s string) error {
		p, err := parseTrustedProxies(s)
		o.trustedProxies = append(o.trustedProxies, p...)
		return err
	})
	if err := fs.Parse(args); err != nil {
		return options{}, err
	}
	if fs.NArg() > 0 {
		return options{}, fmt.Errorf("unexpected arguments: %v", fs.Args())
	}
	if (o.tlsCert == "") != (o.tlsKey == "") {
		return options{}, errors.New("-tls-cert and -tls-key must be given together")
	}
	if u, err := url.Parse(o.downloadURL); err != nil || (u.Scheme != "https" && u.Scheme != "http") || u.Host == "" {
		return options{}, fmt.Errorf("-download-url must be an absolute http(s) URL: %q", o.downloadURL)
	}
	return o, nil
}

// limitFlag は "<回数>/<期間>" の形の引数を登録し、既定値を *dst に入れる。
func limitFlag(fs *flag.FlagSet, dst *ratelimit.Limit, name, def, usage string) {
	l, err := ratelimit.ParseLimit(def)
	if err != nil {
		panic(err) // 既定値は定数なので、誤りはテストで見つかる。
	}
	*dst = l
	fs.Func(name, usage+"（既定値 "+def+"）", func(s string) error {
		l, err := ratelimit.ParseLimit(s)
		if err != nil {
			return err
		}
		*dst = l
		return nil
	})
}

// parseTrustedProxies はコンマ区切りのアドレスか CIDR を読む。アドレスだけなら、そのアドレス 1 つとみなす。
func parseTrustedProxies(s string) ([]netip.Prefix, error) {
	var out []netip.Prefix
	for _, item := range strings.Split(s, ",") {
		item = strings.TrimSpace(item)
		if p, err := netip.ParsePrefix(item); err == nil {
			out = append(out, p.Masked())
			continue
		}
		a, err := netip.ParseAddr(item)
		if err != nil {
			return nil, fmt.Errorf("trusted proxy %q: want an address or CIDR", item)
		}
		a = a.Unmap()
		out = append(out, netip.PrefixFrom(a, a.BitLen()))
	}
	return out, nil
}

// limiters は送信元ごとの上限。
type limiters struct {
	register, lookup, udpRegister, stun *ratelimit.Limiter
}

func newLimiters(o options) (limiters, error) {
	var l limiters
	for _, c := range []struct {
		dst   **ratelimit.Limiter
		limit ratelimit.Limit
	}{
		{&l.register, o.registerLimit},
		{&l.lookup, o.lookupLimit},
		{&l.udpRegister, o.udpRegisterLimit},
		{&l.stun, o.stunLimit},
	} {
		lim, err := ratelimit.New(c.limit, time.Now, ratelimit.DefaultMaxKeys)
		if err != nil {
			return limiters{}, err
		}
		*c.dst = lim
	}
	return l, nil
}

// sweep は満杯に戻った送信元を忘れ、前回から拒んだ要求の数をログに出す。
// 送信元のアドレスはログに出さない（README.md の「ログ」）。
func (l limiters) sweep() {
	var dropped []string
	for _, c := range []struct {
		name string
		lim  *ratelimit.Limiter
	}{
		{"register", l.register}, {"lookup", l.lookup}, {"udp-register", l.udpRegister}, {"stun", l.stun},
	} {
		c.lim.Sweep()
		if n := c.lim.TakeDropped(); n > 0 {
			dropped = append(dropped, fmt.Sprintf("%s=%d", c.name, n))
		}
	}
	if len(dropped) > 0 {
		log.Printf("rate limited: %s", strings.Join(dropped, " "))
	}
}

// run はサーバーを組み立てて起動し、終了シグナルを受けるまで動かす。
func run(o options) error {
	invites := invite.NewRegistry(time.Now, rand.Reader)
	table := signaling.NewTable(time.Now)
	limits, err := newLimiters(o)
	if err != nil {
		return err
	}

	udpAddr, err := net.ResolveUDPAddr("udp", o.udpAddr)
	if err != nil {
		return fmt.Errorf("resolve -udp: %w", err)
	}
	udpConn, err := net.ListenUDP("udp", udpAddr)
	if err != nil {
		return fmt.Errorf("listen udp: %w", err)
	}

	srv := &http.Server{
		Addr: o.httpAddr,
		Handler: httpapi.NewMux(httpapi.Config{
			Invites:        invites,
			DownloadURL:    o.downloadURL,
			RegisterLimit:  limits.register,
			LookupLimit:    limits.lookup,
			TrustedProxies: o.trustedProxies,
		}),
		ReadHeaderTimeout: 5 * time.Second,
		ReadTimeout:       10 * time.Second,
		WriteTimeout:      10 * time.Second,
		IdleTimeout:       60 * time.Second,
	}

	ctx, stop := signal.NotifyContext(context.Background(), syscall.SIGINT, syscall.SIGTERM)
	defer stop()

	errc := make(chan error, 2)
	go func() {
		log.Printf("rendezvous %s: udp on %s", httpapi.Version, udpConn.LocalAddr())
		errc <- udpapi.Serve(udpConn, udpapi.NewHandler(table, udpapi.Limits{Register: limits.udpRegister, STUN: limits.stun}))
	}()
	go func() {
		var err error
		if o.tlsCert != "" {
			log.Printf("rendezvous %s: https on %s", httpapi.Version, o.httpAddr)
			err = srv.ListenAndServeTLS(o.tlsCert, o.tlsKey)
		} else {
			log.Printf("rendezvous %s: http on %s", httpapi.Version, o.httpAddr)
			err = srv.ListenAndServe()
		}
		if errors.Is(err, http.ErrServerClosed) {
			err = nil
		}
		errc <- err
	}()
	go sweep(ctx, invites, table, limits)

	var runErr error
	select {
	case <-ctx.Done():
	case runErr = <-errc:
	}

	shutdownCtx, cancel := context.WithTimeout(context.Background(), shutdownTimeout)
	defer cancel()
	if err := srv.Shutdown(shutdownCtx); err != nil {
		log.Printf("shutdown http: %v", err)
	}
	_ = udpConn.Close()
	return runErr
}

// sweep は ctx が終わるまで、期限切れの招待と登録と、満杯に戻ったレート制限のバケットを定期的に消す。
func sweep(ctx context.Context, invites *invite.Registry, table *signaling.Table, limits limiters) {
	ticker := time.NewTicker(sweepInterval)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			invites.Sweep()
			table.Sweep()
			limits.sweep()
		}
	}
}
