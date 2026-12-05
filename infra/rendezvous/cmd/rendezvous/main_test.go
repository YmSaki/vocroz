// SPDX-License-Identifier: AGPL-3.0-only

package main

import (
	"net/netip"
	"testing"
	"time"

	"github.com/YmSaki/vocroz/infra/rendezvous/internal/ratelimit"
)

func TestParseOptionsDefaults(t *testing.T) {
	o, err := parseOptions(nil)
	if err != nil {
		t.Fatal(err)
	}
	if o.httpAddr != ":8080" || o.udpAddr != ":3478" || o.downloadURL != defaultDownloadURL || o.tlsCert != "" {
		t.Fatalf("parseOptions(nil) = %+v", o)
	}
}

func TestParseOptionsRejectsInconsistentArguments(t *testing.T) {
	for _, args := range [][]string{
		{"-tls-cert", "cert.pem"},
		{"-tls-key", "key.pem"},
		{"-download-url", "javascript:alert(1)"},
		{"-download-url", "/relative"},
		{"extra"},
		{"-unknown"},
		{"-limit-lookup", "30"},
		{"-limit-stun", "0/1m"},
		{"-limit-register", "10/forever"},
		{"-trusted-proxies", "proxy.example.com"},
		{"-trusted-proxies", "10.0.0.0/8,"},
	} {
		if _, err := parseOptions(args); err == nil {
			t.Errorf("parseOptions(%q) error = nil", args)
		}
	}
}

func TestParseOptionsRateLimits(t *testing.T) {
	o, err := parseOptions(nil)
	if err != nil {
		t.Fatal(err)
	}
	if o.lookupLimit != (ratelimit.Limit{Burst: 30, Period: 5 * time.Minute}) || o.registerLimit != (ratelimit.Limit{Burst: 10, Period: time.Hour}) ||
		o.udpRegisterLimit != (ratelimit.Limit{Burst: 120, Period: time.Minute}) || o.stunLimit != (ratelimit.Limit{Burst: 300, Period: time.Minute}) {
		t.Fatalf("default limits = %+v", o)
	}
	if len(o.trustedProxies) != 0 {
		t.Fatalf("default trusted proxies = %v, want none", o.trustedProxies)
	}

	o, err = parseOptions([]string{"-limit-lookup", "5/1m", "-trusted-proxies", "10.0.0.1, 2001:db8::/48", "-trusted-proxies", "::ffff:192.0.2.1"})
	if err != nil {
		t.Fatal(err)
	}
	if o.lookupLimit != (ratelimit.Limit{Burst: 5, Period: time.Minute}) {
		t.Fatalf("lookup limit = %v", o.lookupLimit)
	}
	want := []netip.Prefix{
		netip.MustParsePrefix("10.0.0.1/32"),
		netip.MustParsePrefix("2001:db8::/48"),
		netip.MustParsePrefix("192.0.2.1/32"),
	}
	if len(o.trustedProxies) != len(want) {
		t.Fatalf("trusted proxies = %v, want %v", o.trustedProxies, want)
	}
	for i := range want {
		if o.trustedProxies[i] != want[i] {
			t.Fatalf("trusted proxies = %v, want %v", o.trustedProxies, want)
		}
	}
	if _, err := newLimiters(o); err != nil {
		t.Fatal(err)
	}
}
