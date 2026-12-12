// SPDX-License-Identifier: AGPL-3.0-only
//
// 第三者のコンポーネントの一覧と照合する、リポジトリの事実を読む。
// C++ の依存は cmake/*.cmake の FetchContent_Declare、JUCE に同梱されたものは JUCE の SBOM
// （licenses/juce/JUCE.spdx.json）とリンクするモジュール（cmake/juce.cmake）、UI の依存は
// ui/package.json と ui/package-lock.json から読む。依存の一覧を別に持たず、取得の宣言そのものと
// 照合するため。

package main

import (
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"
	"regexp"
	"strings"
)

// JucePackage は JUCE の SBOM の 1 パッケージのうち、照合に使う値。
type JucePackage struct {
	Name    string
	Version string
	License string
}

// RepoFacts はリポジトリから読んだ依存の事実。
type RepoFacts struct {
	// CMake は FetchContent_Declare の名前と、それを宣言した cmake のファイルの中身。
	CMake map[string]string
	// JuceVersion は JUCE の SBOM の JUCE 本体の版。
	JuceVersion string
	// JuceComponents は、リンクする JUCE のモジュール（依存先を含む）に同梱された第三者のコンポーネント。
	JuceComponents map[string]JucePackage
	// NpmRuntime は UI の実行時の依存（推移的な依存を含む）と、ロックされた版。
	NpmRuntime map[string]string
	// Texts は licenses/texts/ にある空でないファイルの名前。
	Texts map[string]bool
}

const juceSbomPath = "licenses/juce/JUCE.spdx.json"

var (
	fetchContentDeclare = regexp.MustCompile(`FetchContent_Declare\(\s*([A-Za-z0-9_\-]+)`)
	// cmake/juce.cmake で vocroz_juce にリンクする JUCE のモジュール。
	juceModule = regexp.MustCompile(`juce::(juce_[a-z0-9_]+)`)
)

// juceNonModules は juce:: の名前のうち、JUCE のモジュールではないターゲット。
var juceNonModules = map[string]bool{
	"juce_recommended_config_flags": true,
	"juce_webview2":                 true,
}

// ReadRepoFacts はリポジトリのルートから事実を集める。
func ReadRepoFacts(root string) (RepoFacts, error) {
	facts := RepoFacts{}
	var err error
	if facts.CMake, err = readCMakeDeclarations(filepath.Join(root, "cmake")); err != nil {
		return facts, err
	}
	juceCMake, err := os.ReadFile(filepath.Join(root, "cmake", "juce.cmake"))
	if err != nil {
		return facts, fmt.Errorf("cmake/juce.cmake を読めません: %w", err)
	}
	sbom, err := os.ReadFile(filepath.Join(root, juceSbomPath))
	if err != nil {
		return facts, fmt.Errorf("%s を読めません: %w", juceSbomPath, err)
	}
	if facts.JuceVersion, facts.JuceComponents, err = juceComponents(sbom, linkedJuceModules(string(juceCMake))); err != nil {
		return facts, err
	}
	if facts.NpmRuntime, err = readNpmRuntime(filepath.Join(root, "ui")); err != nil {
		return facts, err
	}
	if facts.Texts, err = readTexts(filepath.Join(root, textsDir)); err != nil {
		return facts, err
	}
	return facts, nil
}

func readCMakeDeclarations(dir string) (map[string]string, error) {
	files, err := filepath.Glob(filepath.Join(dir, "*.cmake"))
	if err != nil {
		return nil, err
	}
	decls := map[string]string{}
	for _, path := range files {
		text, err := os.ReadFile(path)
		if err != nil {
			return nil, fmt.Errorf("%s を読めません: %w", path, err)
		}
		for _, m := range fetchContentDeclare.FindAllStringSubmatch(string(text), -1) {
			decls[m[1]] = string(text)
		}
	}
	if len(decls) == 0 {
		return nil, fmt.Errorf("%s に FetchContent_Declare が見つかりません", dir)
	}
	return decls, nil
}

func linkedJuceModules(juceCMake string) []string {
	var modules []string
	seen := map[string]bool{}
	for _, m := range juceModule.FindAllStringSubmatch(juceCMake, -1) {
		name := m[1]
		if juceNonModules[name] || seen[name] {
			continue
		}
		seen[name] = true
		modules = append(modules, name)
	}
	return modules
}

type spdxDocument struct {
	Packages []struct {
		SPDXID          string `json:"SPDXID"`
		Name            string `json:"name"`
		VersionInfo     string `json:"versionInfo"`
		LicenseDeclared string `json:"licenseDeclared"`
	} `json:"packages"`
	Relationships []struct {
		Element string `json:"spdxElementId"`
		Type    string `json:"relationshipType"`
		Related string `json:"relatedSpdxElement"`
	} `json:"relationships"`
}

// juceSpdxID は JUCE のモジュール名（juce_gui_extra）を JUCE の SBOM の SPDXID にする。
func juceSpdxID(module string) string {
	return "SPDXRef-" + strings.ReplaceAll(module, "_", "-")
}

// juceComponents は、リンクするモジュールとその依存先（DEPENDS_ON）に含まれる（CONTAINS）
// 第三者のコンポーネントを返す。
func juceComponents(sbom []byte, modules []string) (string, map[string]JucePackage, error) {
	var doc spdxDocument
	if err := json.Unmarshal(sbom, &doc); err != nil {
		return "", nil, fmt.Errorf("%s を読めません: %w", juceSbomPath, err)
	}
	packages := map[string]JucePackage{}
	version := ""
	for _, p := range doc.Packages {
		packages[p.SPDXID] = JucePackage{Name: p.Name, Version: p.VersionInfo, License: p.LicenseDeclared}
		if p.SPDXID == "SPDXRef-JUCE" {
			version = p.VersionInfo
		}
	}
	if version == "" {
		return "", nil, fmt.Errorf("%s に JUCE 本体（SPDXRef-JUCE）がありません", juceSbomPath)
	}
	dependsOn := map[string][]string{}
	contains := map[string][]string{}
	for _, r := range doc.Relationships {
		switch r.Type {
		case "DEPENDS_ON":
			dependsOn[r.Element] = append(dependsOn[r.Element], r.Related)
		case "CONTAINS":
			contains[r.Element] = append(contains[r.Element], r.Related)
		}
	}
	linked := map[string]bool{}
	stack := []string{}
	for _, m := range modules {
		id := juceSpdxID(m)
		if _, ok := packages[id]; !ok {
			return "", nil, fmt.Errorf("cmake/juce.cmake の %s が %s にありません", m, juceSbomPath)
		}
		stack = append(stack, id)
	}
	for len(stack) > 0 {
		id := stack[len(stack)-1]
		stack = stack[:len(stack)-1]
		if linked[id] {
			continue
		}
		linked[id] = true
		stack = append(stack, dependsOn[id]...)
	}
	components := map[string]JucePackage{}
	for id := range linked {
		for _, child := range contains[id] {
			components[child] = packages[child]
		}
	}
	return version, components, nil
}

type npmPackageJSON struct {
	Dependencies map[string]string `json:"dependencies"`
}

type npmLock struct {
	Packages map[string]struct {
		Version      string            `json:"version"`
		Dependencies map[string]string `json:"dependencies"`
	} `json:"packages"`
}

// readNpmRuntime は UI の実行時の依存を、推移的な依存も含めてロックファイルの版で返す。
// 開発時の依存（devDependencies）は成果物に含めない（docs/adr/0011-ui-frontend-stack.md）。
func readNpmRuntime(uiDir string) (map[string]string, error) {
	var manifest npmPackageJSON
	if err := readJSON(filepath.Join(uiDir, "package.json"), &manifest); err != nil {
		return nil, err
	}
	var lock npmLock
	if err := readJSON(filepath.Join(uiDir, "package-lock.json"), &lock); err != nil {
		return nil, err
	}
	runtime := map[string]string{}
	stack := sortedKeys(manifest.Dependencies)
	for len(stack) > 0 {
		name := stack[len(stack)-1]
		stack = stack[:len(stack)-1]
		if _, done := runtime[name]; done {
			continue
		}
		entry, ok := lock.Packages["node_modules/"+name]
		if !ok {
			return nil, fmt.Errorf("ui/package-lock.json に %s がありません", name)
		}
		runtime[name] = entry.Version
		stack = append(stack, sortedKeys(entry.Dependencies)...)
	}
	return runtime, nil
}

func readJSON(path string, out any) error {
	text, err := os.ReadFile(path)
	if err != nil {
		return fmt.Errorf("%s を読めません: %w", path, err)
	}
	if err := json.Unmarshal(text, out); err != nil {
		return fmt.Errorf("%s を読めません: %w", path, err)
	}
	return nil
}

func readTexts(dir string) (map[string]bool, error) {
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil, fmt.Errorf("%s を読めません: %w", dir, err)
	}
	texts := map[string]bool{}
	for _, e := range entries {
		info, err := e.Info()
		if err != nil {
			return nil, err
		}
		if !e.IsDir() && info.Size() > 0 {
			texts[e.Name()] = true
		}
	}
	return texts, nil
}
