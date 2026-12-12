// SPDX-License-Identifier: AGPL-3.0-only
//
// notices.go の単体テスト。生成物が最新かの判定を確かめる。

package main

import "testing"

func TestNoticesMatchIgnoresCrlfFromCheckout(t *testing.T) {
	want := "VOCROZ\n\nlicense\n"
	if !noticesMatch([]byte("VOCROZ\r\n\r\nlicense\r\n"), want) {
		t.Fatal("CRLF でチェックアウトした同じ内容を、古いと判定しました")
	}
	if !noticesMatch([]byte(want), want) {
		t.Fatal("同じ内容を、古いと判定しました")
	}
}

func TestNoticesMatchDetectsChangedText(t *testing.T) {
	if noticesMatch([]byte("VOCROZ\r\n\r\nold license\r\n"), "VOCROZ\n\nlicense\n") {
		t.Fatal("内容の違う生成物を、最新と判定しました")
	}
}
