// SPDX-License-Identifier: AGPL-3.0-only
//
// 配布物の SBOM（CycloneDX 1.6 の JSON）を、第三者のコンポーネントの一覧（licenses/components.json）
// から作る。外部サービスも鍵も使わない。一覧は inventory.go のテストで網羅を確かめているので、
// SBOM の漏れも同じテストで防げる（docs/adr/0062-third-party-notices-and-release.md）。

package main

import (
	"crypto/sha256"
	"encoding/json"
	"flag"
	"fmt"
	"os"
	"strings"
	"time"
)

// SbomOptions は SBOM の VOCROZ 自身の情報。
type SbomOptions struct {
	Version   string    // VOCROZ の版（x.y.z）
	Revision  string    // 配布物を作ったコミット。空なら書かない
	SourceURL string    // 対応するソースの入手先
	Timestamp time.Time // SBOM を作った時刻
}

type cdxLicense struct {
	License    *cdxLicenseRef `json:"license,omitempty"`
	Expression string         `json:"expression,omitempty"`
}

type cdxLicenseRef struct {
	ID   string `json:"id,omitempty"`
	Name string `json:"name,omitempty"`
}

type cdxReference struct {
	Type string `json:"type"`
	URL  string `json:"url"`
}

type cdxProperty struct {
	Name  string `json:"name"`
	Value string `json:"value"`
}

type cdxComponent struct {
	Type               string         `json:"type"`
	BomRef             string         `json:"bom-ref"`
	Name               string         `json:"name"`
	Version            string         `json:"version,omitempty"`
	Licenses           []cdxLicense   `json:"licenses,omitempty"`
	Purl               string         `json:"purl,omitempty"`
	ExternalReferences []cdxReference `json:"externalReferences,omitempty"`
	Properties         []cdxProperty  `json:"properties,omitempty"`
}

type cdxDependency struct {
	Ref       string   `json:"ref"`
	DependsOn []string `json:"dependsOn"`
}

type cdxBom struct {
	BomFormat    string `json:"bomFormat"`
	SpecVersion  string `json:"specVersion"`
	SerialNumber string `json:"serialNumber"`
	Version      int    `json:"version"`
	Metadata     struct {
		Timestamp string `json:"timestamp"`
		Tools     struct {
			Components []cdxComponent `json:"components"`
		} `json:"tools"`
		Component cdxComponent `json:"component"`
	} `json:"metadata"`
	Components   []cdxComponent  `json:"components"`
	Dependencies []cdxDependency `json:"dependencies"`
}

// vocrozBomRef は SBOM の中の VOCROZ 自身の参照名。
const vocrozBomRef = "vocroz"

// cdxLicenses は SPDX の識別子か式を CycloneDX の licenses にする。
// LicenseRef- で始まるものは SPDX の一覧にないので、id ではなく name に入れる。
func cdxLicenses(spdx string) []cdxLicense {
	switch {
	case strings.Contains(spdx, " "):
		return []cdxLicense{{Expression: spdx}}
	case strings.HasPrefix(spdx, "LicenseRef-"):
		return []cdxLicense{{License: &cdxLicenseRef{Name: spdx}}}
	default:
		return []cdxLicense{{License: &cdxLicenseRef{ID: spdx}}}
	}
}

// serialNumber は同じ版とリビジョンから同じ値を作る（RFC 4122 の形の URN）。
// 作り直しても SBOM の差分が時刻だけになるよう、乱数を使わない。
func serialNumber(opts SbomOptions) string {
	sum := sha256.Sum256([]byte("vocroz-sbom\n" + opts.Version + "\n" + opts.Revision))
	b := sum[:16]
	b[6] = (b[6] & 0x0f) | 0x50 // 名前から決める UUID（バージョン 5 の形）
	b[8] = (b[8] & 0x3f) | 0x80
	return fmt.Sprintf("urn:uuid:%x-%x-%x-%x-%x", b[0:4], b[4:6], b[6:8], b[8:10], b[10:16])
}

// BuildSbom は一覧から CycloneDX の SBOM を組み立てる。
func BuildSbom(inv Inventory, opts SbomOptions) (cdxBom, error) {
	if opts.Version == "" || opts.SourceURL == "" {
		return cdxBom{}, fmt.Errorf("版とソースの入手先を指定してください")
	}
	var bom cdxBom
	bom.BomFormat = "CycloneDX"
	bom.SpecVersion = "1.6"
	bom.SerialNumber = serialNumber(opts)
	bom.Version = 1
	bom.Metadata.Timestamp = opts.Timestamp.UTC().Format(time.RFC3339)
	bom.Metadata.Tools.Components = []cdxComponent{{Type: "application", BomRef: "vocroz-release-tools", Name: "vocroz tools/release"}}
	self := cdxComponent{
		Type:               "application",
		BomRef:             vocrozBomRef,
		Name:               "VOCROZ",
		Version:            opts.Version,
		Licenses:           cdxLicenses("AGPL-3.0-only"),
		ExternalReferences: []cdxReference{{Type: "vcs", URL: opts.SourceURL}},
	}
	if opts.Revision != "" {
		self.Properties = []cdxProperty{{Name: "vocroz:source-revision", Value: opts.Revision}}
	}
	bom.Metadata.Component = self

	dependsOn := []string{}
	for _, c := range inv.Components {
		component := cdxComponent{
			Type:               "library",
			BomRef:             c.ID,
			Name:               c.Name,
			Licenses:           cdxLicenses(c.License),
			Purl:               c.Purl,
			ExternalReferences: []cdxReference{{Type: "website", URL: c.URL}},
		}
		if c.Version != "NOASSERTION" {
			component.Version = c.Version
		}
		bom.Components = append(bom.Components, component)
		dependsOn = append(dependsOn, c.ID)
	}
	bom.Dependencies = []cdxDependency{{Ref: vocrozBomRef, DependsOn: dependsOn}}
	return bom, nil
}

// runSbom は sbom サブコマンド。一覧をリポジトリと照合してから SBOM を書く。
// 照合に失敗した一覧から SBOM を作ると、漏れのある SBOM を配ってしまうため。
func runSbom(args []string) error {
	fs := flag.NewFlagSet("sbom", flag.ExitOnError)
	root := fs.String("root", "../..", "リポジトリのルート")
	version := fs.String("version", "", "VOCROZ の版（x.y.z）")
	revision := fs.String("revision", "", "配布物を作ったコミット")
	sourceURL := fs.String("source-url", "", "対応するソースの入手先の URL")
	out := fs.String("out", "", "書き出すファイル（省略時は標準出力）")
	_ = fs.Parse(args)

	inv, err := LoadInventory(*root)
	if err != nil {
		return err
	}
	facts, err := ReadRepoFacts(*root)
	if err != nil {
		return err
	}
	if problems := CheckInventory(inv, facts); len(problems) > 0 {
		return fmt.Errorf("%s とリポジトリの依存が合いません:\n  %s", inventoryPath, strings.Join(problems, "\n  "))
	}
	bom, err := BuildSbom(inv, SbomOptions{Version: *version, Revision: *revision, SourceURL: *sourceURL, Timestamp: time.Now()})
	if err != nil {
		return err
	}
	text, err := json.MarshalIndent(bom, "", "  ")
	if err != nil {
		return err
	}
	text = append(text, '\n')
	if *out == "" {
		_, err = os.Stdout.Write(text)
		return err
	}
	return os.WriteFile(*out, text, 0o644)
}
