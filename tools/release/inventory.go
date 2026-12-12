// SPDX-License-Identifier: AGPL-3.0-only
//
// 製品に含む第三者のコンポーネントの一覧（licenses/components.json）の読み込みと、
// リポジトリの実際の依存との照合。一覧の漏れと古い版を、配布する前にテストで見つけるため
// （docs/adr/0062-third-party-notices-and-release.md）。

package main

import (
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strings"
)

// Source はコンポーネントがどこから製品に入るかを表す。1 つのフィールドだけを使う。
type Source struct {
	// CMake は cmake/*.cmake の FetchContent_Declare の名前。
	CMake string `json:"cmake,omitempty"`
	// Pin は取得するソースを固定する値（コミット、タグ、URL_HASH の SHA-256）。
	// 宣言した cmake のファイルに同じ文字列があることを確かめ、版の上げ忘れを見つける。
	Pin string `json:"pin,omitempty"`
	// Juce は JUCE の SBOM（JUCE.spdx.json）で JUCE に同梱されたコンポーネントの SPDXID。
	Juce string `json:"juce,omitempty"`
	// Npm は ui/package.json の実行時の依存（dependencies）のパッケージ名。
	Npm string `json:"npm,omitempty"`
	// Bundled はビルドの取得物ではなく配布物に同梱するもの（実行時ライブラリやインストーラーの部品）。
	// 自動では照合できないので、同梱している場所を書く。
	Bundled string `json:"bundled,omitempty"`
}

// Component は配布物に含む第三者のコンポーネント 1 つ。
type Component struct {
	ID          string `json:"id"`
	Name        string `json:"name"`
	Version     string `json:"version"`
	License     string `json:"license"` // SPDX の識別子か式。デュアルライセンスなら VOCROZ が選んだもの
	LicenseNote string `json:"license_note,omitempty"`
	URL         string `json:"url"`
	Purl        string `json:"purl"`
	Text        string `json:"text"` // licenses/texts/ のライセンス文のファイル名
	Source      Source `json:"source"`
}

// Exclusion は、リポジトリの依存にはあるが配布物には含まないものと、その理由。
type Exclusion struct {
	CMake  string `json:"cmake,omitempty"`
	Juce   string `json:"juce,omitempty"`
	Npm    string `json:"npm,omitempty"`
	Reason string `json:"reason"`
}

// Inventory は licenses/components.json の全体。
type Inventory struct {
	Components []Component `json:"components"`
	Excluded   []Exclusion `json:"excluded"`
}

// inventoryPath と textsDir はリポジトリのルートからの相対パス。
const (
	inventoryPath = "licenses/components.json"
	textsDir      = "licenses/texts"
	noticesPath   = "licenses/THIRD-PARTY-NOTICES.txt"
)

// LoadInventory は一覧を読む。知らないキーは書き間違いとみなして拒否する。
func LoadInventory(root string) (Inventory, error) {
	f, err := os.Open(filepath.Join(root, inventoryPath))
	if err != nil {
		return Inventory{}, fmt.Errorf("一覧を開けません: %w", err)
	}
	defer f.Close()
	dec := json.NewDecoder(f)
	dec.DisallowUnknownFields()
	var inv Inventory
	if err := dec.Decode(&inv); err != nil {
		return Inventory{}, fmt.Errorf("%s を読めません: %w", inventoryPath, err)
	}
	return inv, nil
}

// CheckInventory は一覧とリポジトリの事実を照合し、問題を 1 行ずつ返す。空なら問題なし。
func CheckInventory(inv Inventory, facts RepoFacts) []string {
	var problems []string
	report := func(format string, args ...any) {
		problems = append(problems, fmt.Sprintf(format, args...))
	}

	includedCMake := map[string]bool{}
	includedJuce := map[string]bool{}
	includedNpm := map[string]bool{}
	ids := map[string]bool{}
	for _, c := range inv.Components {
		if c.ID == "" || c.Name == "" || c.Version == "" || c.License == "" || c.URL == "" || c.Purl == "" || c.Text == "" {
			report("%q: id、name、version、license、url、purl、text のどれかが空です", c.ID)
		}
		if ids[c.ID] {
			report("%q: id が重複しています", c.ID)
		}
		ids[c.ID] = true
		if !facts.Texts[c.Text] {
			report("%q: ライセンス文 %s/%s がないか空です", c.ID, textsDir, c.Text)
		}
		checkSource(c, facts, report)
		includedCMake[c.Source.CMake] = c.Source.CMake != ""
		includedJuce[c.Source.Juce] = c.Source.Juce != ""
		includedNpm[c.Source.Npm] = c.Source.Npm != ""
	}

	excludedCMake := map[string]bool{}
	excludedJuce := map[string]bool{}
	excludedNpm := map[string]bool{}
	for _, e := range inv.Excluded {
		if e.Reason == "" {
			report("除外 %+v: reason が空です", e)
		}
		switch {
		case e.CMake != "":
			excludedCMake[e.CMake] = true
			if _, ok := facts.CMake[e.CMake]; !ok {
				report("除外 %q: cmake/*.cmake に宣言がありません（古い除外を消してください）", e.CMake)
			}
		case e.Juce != "":
			excludedJuce[e.Juce] = true
			if _, ok := facts.JuceComponents[e.Juce]; !ok {
				report("除外 %q: リンクする JUCE のモジュールに含まれていません（古い除外を消してください）", e.Juce)
			}
		case e.Npm != "":
			excludedNpm[e.Npm] = true
			if _, ok := facts.NpmRuntime[e.Npm]; !ok {
				report("除外 %q: UI の実行時の依存にありません（古い除外を消してください）", e.Npm)
			}
		default:
			report("除外 %+v: cmake、juce、npm のどれも指定していません", e)
		}
	}

	for _, name := range sortedKeys(facts.CMake) {
		if !includedCMake[name] && !excludedCMake[name] {
			report("cmake の %q が一覧にありません。components に加えるか、配布物に含めない理由を excluded に書いてください", name)
		}
	}
	for _, id := range sortedKeys(facts.JuceComponents) {
		if !includedJuce[id] && !excludedJuce[id] {
			report("JUCE に同梱された %q（%s）が一覧にありません", id, facts.JuceComponents[id].Name)
		}
	}
	for _, name := range sortedKeys(facts.NpmRuntime) {
		if !includedNpm[name] && !excludedNpm[name] {
			report("UI の実行時の依存 %q が一覧にありません", name)
		}
	}
	return problems
}

// checkSource は 1 つのコンポーネントの出どころが、リポジトリの今の依存と合っているかを確かめる。
func checkSource(c Component, facts RepoFacts, report func(string, ...any)) {
	s := c.Source
	switch {
	case s.CMake != "":
		text, ok := facts.CMake[s.CMake]
		switch {
		case !ok:
			report("%q: cmake/*.cmake に FetchContent_Declare(%s) がありません", c.ID, s.CMake)
		case s.Pin == "":
			report("%q: pin が空です", c.ID)
		case !strings.Contains(text, s.Pin):
			report("%q: pin %s が cmake のファイルにありません。版を上げたなら version、pin、ライセンス文を更新してください", c.ID, s.Pin)
		}
		if s.CMake == "juce" && facts.JuceVersion != c.Version {
			report("%q: version %s が licenses/juce/JUCE.spdx.json の版 %s と違います。JUCE を上げたなら JUCE.spdx.json も取り直してください", c.ID, c.Version, facts.JuceVersion)
		}
	case s.Juce != "":
		pkg, ok := facts.JuceComponents[s.Juce]
		switch {
		case !ok:
			report("%q: %s はリンクする JUCE のモジュールに含まれていません", c.ID, s.Juce)
		case pkg.Version != c.Version:
			report("%q: version %s が JUCE の SBOM の %s と違います", c.ID, c.Version, pkg.Version)
		}
	case s.Npm != "":
		locked, ok := facts.NpmRuntime[s.Npm]
		switch {
		case !ok:
			report("%q: %s は UI の実行時の依存にありません", c.ID, s.Npm)
		case locked != c.Version:
			report("%q: version %s が ui/package-lock.json の %s と違います", c.ID, c.Version, locked)
		}
	case s.Bundled != "":
		// 実行時ライブラリやインストーラーの部品は取得の宣言がないので照合しない。
	default:
		report("%q: source に cmake、juce、npm、bundled のどれもありません", c.ID)
	}
}

func sortedKeys[V any](m map[string]V) []string {
	keys := make([]string, 0, len(m))
	for k := range m {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	return keys
}
