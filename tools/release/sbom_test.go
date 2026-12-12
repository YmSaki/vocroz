// SPDX-License-Identifier: AGPL-3.0-only
//
// SBOM（CycloneDX）の組み立てのテスト。

package main

import (
	"encoding/json"
	"strings"
	"testing"
	"time"
)

func sbomOptions() SbomOptions {
	return SbomOptions{
		Version:   "0.1.0",
		Revision:  "0123abcd",
		SourceURL: "https://example.invalid/vocroz",
		Timestamp: time.Date(2026, time.December, 12, 0, 0, 0, 0, time.UTC),
	}
}

func TestBuildSbomListsEveryComponentWithLicenseAndPurl(t *testing.T) {
	inv := sampleInventory()
	bom, err := BuildSbom(inv, sbomOptions())
	if err != nil {
		t.Fatal(err)
	}
	if bom.BomFormat != "CycloneDX" || bom.SpecVersion != "1.6" {
		t.Fatalf("形式 = %s %s", bom.BomFormat, bom.SpecVersion)
	}
	if bom.Metadata.Component.Version != "0.1.0" || bom.Metadata.Component.Licenses[0].License.ID != "AGPL-3.0-only" {
		t.Fatalf("VOCROZ 自身の情報が違う: %+v", bom.Metadata.Component)
	}
	if len(bom.Components) != len(inv.Components) {
		t.Fatalf("コンポーネントの数 = %d, want %d", len(bom.Components), len(inv.Components))
	}
	for i, c := range bom.Components {
		if c.BomRef != inv.Components[i].ID || c.Purl != inv.Components[i].Purl || len(c.Licenses) != 1 {
			t.Fatalf("コンポーネント %d が一覧と違う: %+v", i, c)
		}
	}
	if len(bom.Dependencies) != 1 || len(bom.Dependencies[0].DependsOn) != len(inv.Components) {
		t.Fatalf("依存の関係が違う: %+v", bom.Dependencies)
	}
}

func TestBuildSbomMapsLicenseKinds(t *testing.T) {
	if got := cdxLicenses("MIT")[0]; got.License == nil || got.License.ID != "MIT" {
		t.Fatalf("SPDX の識別子: %+v", got)
	}
	if got := cdxLicenses("LicenseRef-Public-Domain")[0]; got.License == nil || got.License.Name != "LicenseRef-Public-Domain" || got.License.ID != "" {
		t.Fatalf("LicenseRef: %+v", got)
	}
	if got := cdxLicenses("BSD-3-Clause AND MIT")[0]; got.Expression != "BSD-3-Clause AND MIT" {
		t.Fatalf("式: %+v", got)
	}
}

func TestBuildSbomOmitsUnknownVersionAndIsDeterministicExceptTimestamp(t *testing.T) {
	inv := sampleInventory()
	inv.Components[0].Version = "NOASSERTION"
	first, err := BuildSbom(inv, sbomOptions())
	if err != nil {
		t.Fatal(err)
	}
	if first.Components[0].Version != "" {
		t.Fatalf("NOASSERTION を版として書いた: %q", first.Components[0].Version)
	}
	opts := sbomOptions()
	opts.Timestamp = opts.Timestamp.Add(time.Hour)
	second, _ := BuildSbom(inv, opts)
	if first.SerialNumber != second.SerialNumber || !strings.HasPrefix(first.SerialNumber, "urn:uuid:") {
		t.Fatalf("同じ版とリビジョンで serialNumber が変わった: %s %s", first.SerialNumber, second.SerialNumber)
	}
	text, err := json.Marshal(first)
	if err != nil || !strings.Contains(string(text), `"bom-ref":"vocroz"`) {
		t.Fatalf("JSON にできない: %v", err)
	}
}

func TestBuildSbomRequiresVersionAndSource(t *testing.T) {
	opts := sbomOptions()
	opts.Version = ""
	if _, err := BuildSbom(sampleInventory(), opts); err == nil {
		t.Fatal("版がないのに作った")
	}
}

func TestRepositorySbomCoversInventory(t *testing.T) {
	inv, err := LoadInventory(repoRoot)
	if err != nil {
		t.Fatal(err)
	}
	bom, err := BuildSbom(inv, sbomOptions())
	if err != nil {
		t.Fatal(err)
	}
	if len(bom.Components) != len(inv.Components) {
		t.Fatalf("SBOM のコンポーネントの数 = %d, want %d", len(bom.Components), len(inv.Components))
	}
}
