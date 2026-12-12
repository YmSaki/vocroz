// SPDX-License-Identifier: AGPL-3.0-only
//
// 第三者のライセンス文をまとめたファイル（licenses/THIRD-PARTY-NOTICES.txt）を一覧から作る。
// このファイルはインストーラーと更新パッケージに同梱し、UI の「このアプリについて」でも表示する
// （docs/adr/0062-third-party-notices-and-release.md）。生成物もコミットし、UI のビルドと
// インストーラーの作成が Go なしで同じファイルを使えるようにする。テストが一覧との一致を確かめる。

package main

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
)

// noticesRule は各コンポーネントの区切りの線。
var noticesRule = strings.Repeat("-", 78)

// RenderNotices は一覧の順にライセンス文を並べたテキストを返す。改行は LF にそろえる。
func RenderNotices(inv Inventory, root string) (string, error) {
	var b strings.Builder
	b.WriteString("VOCROZ - Third-party software notices\n")
	b.WriteString(strings.Repeat("=", 37) + "\n\n")
	b.WriteString("VOCROZ is licensed under the GNU Affero General Public License v3.0 only\n")
	b.WriteString("(AGPL-3.0-only). The full license text is in LICENSE.txt next to this file.\n")
	b.WriteString("The Corresponding Source of each release is published with the release;\n")
	b.WriteString("\"About VOCROZ\" in the app shows where to get it.\n\n")
	b.WriteString("VOCROZ and its installer include the third-party software listed below.\n")
	b.WriteString("Each entry is followed by its copyright notice and license text.\n\n")
	b.WriteString("This file is generated from licenses/components.json by\n")
	b.WriteString("`go run . notices` in tools/release. Do not edit it by hand.\n\n")
	for i, c := range inv.Components {
		fmt.Fprintf(&b, "%2d. %s (%s)\n", i+1, displayName(c), c.License)
	}
	for _, c := range inv.Components {
		text, err := os.ReadFile(filepath.Join(root, textsDir, c.Text))
		if err != nil {
			return "", fmt.Errorf("%q のライセンス文を読めません: %w", c.ID, err)
		}
		fmt.Fprintf(&b, "\n%s\n%s\n", noticesRule, displayName(c))
		fmt.Fprintf(&b, "License: %s\n", c.License)
		if c.LicenseNote != "" {
			fmt.Fprintf(&b, "Note: %s\n", c.LicenseNote)
		}
		fmt.Fprintf(&b, "Source: %s\n%s\n\n", c.URL, noticesRule)
		body := strings.ReplaceAll(string(text), "\r\n", "\n")
		b.WriteString(strings.TrimRight(body, "\n") + "\n")
	}
	return b.String(), nil
}

// displayName は名前と版を返す。版を特定できないもの（NOASSERTION）は名前だけにする。
func displayName(c Component) string {
	if c.Version == "NOASSERTION" {
		return c.Name
	}
	return c.Name + " " + c.Version
}

// runNotices は notices サブコマンド。一覧を照合してからファイルを書く。
// -check では書かずに、照合の結果と生成物が最新かだけを確かめる（CI とリリースのワークフロー用）。
func runNotices(root string, check bool) error {
	inv, err := LoadInventory(root)
	if err != nil {
		return err
	}
	facts, err := ReadRepoFacts(root)
	if err != nil {
		return err
	}
	if problems := CheckInventory(inv, facts); len(problems) > 0 {
		return fmt.Errorf("%s とリポジトリの依存が合いません:\n  %s", inventoryPath, strings.Join(problems, "\n  "))
	}
	text, err := RenderNotices(inv, root)
	if err != nil {
		return err
	}
	path := filepath.Join(root, noticesPath)
	if check {
		current, err := os.ReadFile(path)
		if err != nil || !noticesMatch(current, text) {
			return fmt.Errorf("%s が一覧と合っていません。tools/release で go run . notices を実行してください", noticesPath)
		}
		return nil
	}
	return os.WriteFile(path, []byte(text), 0o644)
}

// noticesMatch は、チェックアウトした生成物が生成し直した内容と同じかを返す。リリースの Windows の
// ランナーは core.autocrlf で改行を CRLF にしてチェックアウトするので、改行の違いだけでは食い違いとしない。
func noticesMatch(current []byte, want string) bool {
	return strings.ReplaceAll(string(current), "\r\n", "\n") == want
}
