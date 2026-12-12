// SPDX-License-Identifier: AGPL-3.0-only
//
// 第三者のコンポーネントの一覧の照合のテスト。前半はリポジトリそのものを照合し、依存を足したり
// 版を上げたりしたのに一覧とライセンス文を直し忘れた変更を CI で止める。後半は照合の規則が
// 漏れを見つけることを、作った事実で確かめる。

package main

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// repoRoot はこのテストから見たリポジトリのルート（tools/release の 2 つ上）。
const repoRoot = "../.."

func TestRepositoryInventoryCoversEveryDistributedDependency(t *testing.T) {
	inv, err := LoadInventory(repoRoot)
	if err != nil {
		t.Fatal(err)
	}
	facts, err := ReadRepoFacts(repoRoot)
	if err != nil {
		t.Fatal(err)
	}
	if problems := CheckInventory(inv, facts); len(problems) > 0 {
		t.Fatalf("licenses/components.json を直してください:\n  %s", strings.Join(problems, "\n  "))
	}
}

func TestRepositoryNoticesFileIsUpToDate(t *testing.T) {
	inv, err := LoadInventory(repoRoot)
	if err != nil {
		t.Fatal(err)
	}
	want, err := RenderNotices(inv, repoRoot)
	if err != nil {
		t.Fatal(err)
	}
	got, err := os.ReadFile(filepath.Join(repoRoot, noticesPath))
	if err != nil {
		t.Fatal(err)
	}
	if string(got) != want {
		t.Fatalf("%s が古いままです。tools/release で go run . notices を実行してください", noticesPath)
	}
}

// sampleFacts は照合の規則を確かめるための、小さなリポジトリの事実。
func sampleFacts() RepoFacts {
	return RepoFacts{
		CMake: map[string]string{
			"opus":       "FetchContent_Declare(opus URL_HASH SHA256=aaaa)",
			"googletest": "FetchContent_Declare(googletest)",
		},
		JuceVersion: "9.0.5",
		JuceComponents: map[string]JucePackage{
			"SPDXRef-juce-core.zlib": {Name: "zlib", Version: "1.3.2"},
		},
		NpmRuntime: map[string]string{"preact": "10.29.8"},
		Texts:      map[string]bool{"opus.txt": true, "zlib.txt": true, "preact.txt": true},
	}
}

func sampleInventory() Inventory {
	component := func(id, version, text string, source Source) Component {
		return Component{ID: id, Name: id, Version: version, License: "MIT", URL: "https://example.invalid",
			Purl: "pkg:generic/" + id, Text: text, Source: source}
	}
	return Inventory{
		Components: []Component{
			component("opus", "1.5.2", "opus.txt", Source{CMake: "opus", Pin: "aaaa"}),
			component("zlib", "1.3.2", "zlib.txt", Source{Juce: "SPDXRef-juce-core.zlib"}),
			component("preact", "10.29.8", "preact.txt", Source{Npm: "preact"}),
		},
		Excluded: []Exclusion{{CMake: "googletest", Reason: "テストだけ"}},
	}
}

// expectProblem は照合の結果に want を含む問題が 1 つ以上あることを確かめる。
func expectProblem(t *testing.T, problems []string, want string) {
	t.Helper()
	for _, p := range problems {
		if strings.Contains(p, want) {
			return
		}
	}
	t.Fatalf("%q を含む問題が報告されませんでした: %v", want, problems)
}

func TestCheckInventoryAcceptsMatchingFacts(t *testing.T) {
	if problems := CheckInventory(sampleInventory(), sampleFacts()); len(problems) > 0 {
		t.Fatalf("問題がないはずが報告された: %v", problems)
	}
}

func TestCheckInventoryReportsNewCMakeDependency(t *testing.T) {
	facts := sampleFacts()
	facts.CMake["libsrt"] = "FetchContent_Declare(libsrt)"
	expectProblem(t, CheckInventory(sampleInventory(), facts), `"libsrt" が一覧にありません`)
}

func TestCheckInventoryReportsChangedPin(t *testing.T) {
	facts := sampleFacts()
	facts.CMake["opus"] = "FetchContent_Declare(opus URL_HASH SHA256=bbbb)"
	expectProblem(t, CheckInventory(sampleInventory(), facts), "pin aaaa が cmake のファイルにありません")
}

func TestCheckInventoryReportsNewJuceComponent(t *testing.T) {
	facts := sampleFacts()
	facts.JuceComponents["SPDXRef-juce-graphics.libpng"] = JucePackage{Name: "libpng", Version: "1.6.58"}
	expectProblem(t, CheckInventory(sampleInventory(), facts), "SPDXRef-juce-graphics.libpng")
}

func TestCheckInventoryReportsJuceComponentVersionChange(t *testing.T) {
	facts := sampleFacts()
	facts.JuceComponents["SPDXRef-juce-core.zlib"] = JucePackage{Name: "zlib", Version: "1.3.3"}
	expectProblem(t, CheckInventory(sampleInventory(), facts), "JUCE の SBOM の 1.3.3")
}

func TestCheckInventoryReportsNewNpmRuntimeDependency(t *testing.T) {
	facts := sampleFacts()
	facts.NpmRuntime["htm"] = "3.1.1"
	expectProblem(t, CheckInventory(sampleInventory(), facts), `UI の実行時の依存 "htm"`)
}

func TestCheckInventoryReportsNpmVersionChange(t *testing.T) {
	facts := sampleFacts()
	facts.NpmRuntime["preact"] = "11.0.0"
	expectProblem(t, CheckInventory(sampleInventory(), facts), "ui/package-lock.json の 11.0.0")
}

func TestCheckInventoryReportsMissingLicenseText(t *testing.T) {
	facts := sampleFacts()
	delete(facts.Texts, "zlib.txt")
	expectProblem(t, CheckInventory(sampleInventory(), facts), "licenses/texts/zlib.txt")
}

func TestCheckInventoryReportsStaleExclusion(t *testing.T) {
	facts := sampleFacts()
	delete(facts.CMake, "googletest")
	expectProblem(t, CheckInventory(sampleInventory(), facts), `除外 "googletest"`)
}

func TestCheckInventoryReportsJuceVersionMismatch(t *testing.T) {
	inv := sampleInventory()
	inv.Components = append(inv.Components, Component{ID: "juce", Name: "JUCE", Version: "9.0.6", License: "AGPL-3.0-only",
		URL: "https://example.invalid", Purl: "pkg:generic/juce", Text: "opus.txt",
		Source: Source{CMake: "juce", Pin: "cafe"}})
	facts := sampleFacts()
	facts.CMake["juce"] = "set(VOCROZ_JUCE_COMMIT cafe)\nFetchContent_Declare(juce)"
	expectProblem(t, CheckInventory(inv, facts), "JUCE.spdx.json の版 9.0.5")
}
