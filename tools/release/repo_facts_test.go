// SPDX-License-Identifier: AGPL-3.0-only
//
// リポジトリの事実を読む部分のテスト。JUCE のモジュールの依存をたどる規則と、UI の推移的な
// 実行時の依存の読み方を、小さな入力で確かめる。

package main

import (
	"os"
	"path/filepath"
	"reflect"
	"testing"
)

const sampleJuceSbom = `{
  "packages": [
    {"SPDXID": "SPDXRef-JUCE", "name": "JUCE", "versionInfo": "9.0.5"},
    {"SPDXID": "SPDXRef-juce-gui-extra", "name": "juce_gui_extra", "versionInfo": "9.0.5"},
    {"SPDXID": "SPDXRef-juce-core", "name": "juce_core", "versionInfo": "9.0.5"},
    {"SPDXID": "SPDXRef-juce-opengl", "name": "juce_opengl", "versionInfo": "9.0.5"},
    {"SPDXID": "SPDXRef-juce-core.zlib", "name": "zlib", "versionInfo": "1.3.2"},
    {"SPDXID": "SPDXRef-juce-gui-extra.webview", "name": "webview", "versionInfo": "1.0.0"},
    {"SPDXID": "SPDXRef-juce-opengl.headers", "name": "headers", "versionInfo": "1"}
  ],
  "relationships": [
    {"spdxElementId": "SPDXRef-juce-gui-extra", "relationshipType": "DEPENDS_ON", "relatedSpdxElement": "SPDXRef-juce-core"},
    {"spdxElementId": "SPDXRef-juce-core", "relationshipType": "CONTAINS", "relatedSpdxElement": "SPDXRef-juce-core.zlib"},
    {"spdxElementId": "SPDXRef-juce-gui-extra", "relationshipType": "CONTAINS", "relatedSpdxElement": "SPDXRef-juce-gui-extra.webview"},
    {"spdxElementId": "SPDXRef-juce-opengl", "relationshipType": "CONTAINS", "relatedSpdxElement": "SPDXRef-juce-opengl.headers"}
  ]
}`

func TestLinkedJuceModulesSkipsNonModuleTargets(t *testing.T) {
	cmake := "target_link_libraries(vocroz_juce PRIVATE juce::juce_gui_extra juce::juce_audio_formats\n" +
		"PUBLIC juce::juce_recommended_config_flags)\ntarget_link_libraries(vocroz_juce PRIVATE juce::juce_webview2 juce::juce_gui_extra)"
	got := linkedJuceModules(cmake)
	want := []string{"juce_gui_extra", "juce_audio_formats"}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("got %v, want %v", got, want)
	}
}

func TestJuceComponentsFollowsModuleDependencies(t *testing.T) {
	version, components, err := juceComponents([]byte(sampleJuceSbom), []string{"juce_gui_extra"})
	if err != nil {
		t.Fatal(err)
	}
	if version != "9.0.5" {
		t.Fatalf("version = %q", version)
	}
	// juce_core は juce_gui_extra の依存先なので、その中の zlib も含む。リンクしない juce_opengl の中身は含まない。
	if _, ok := components["SPDXRef-juce-core.zlib"]; !ok {
		t.Fatalf("依存先のモジュールのコンポーネントがない: %v", components)
	}
	if _, ok := components["SPDXRef-juce-gui-extra.webview"]; !ok {
		t.Fatalf("リンクするモジュールのコンポーネントがない: %v", components)
	}
	if _, ok := components["SPDXRef-juce-opengl.headers"]; ok || len(components) != 2 {
		t.Fatalf("リンクしないモジュールのコンポーネントを含んだ: %v", components)
	}
}

func TestJuceComponentsRejectsUnknownModule(t *testing.T) {
	if _, _, err := juceComponents([]byte(sampleJuceSbom), []string{"juce_unknown"}); err == nil {
		t.Fatal("SBOM にないモジュールを受け付けた")
	}
}

func TestReadNpmRuntimeIncludesTransitiveDependenciesOnly(t *testing.T) {
	dir := t.TempDir()
	write := func(name, text string) {
		if err := os.WriteFile(filepath.Join(dir, name), []byte(text), 0o644); err != nil {
			t.Fatal(err)
		}
	}
	write("package.json", `{"dependencies": {"a": "1.0.0"}, "devDependencies": {"vite": "7.0.0"}}`)
	write("package-lock.json", `{"packages": {
	  "": {"dependencies": {"a": "1.0.0"}},
	  "node_modules/a": {"version": "1.0.0", "dependencies": {"b": "^2"}},
	  "node_modules/b": {"version": "2.1.0"},
	  "node_modules/vite": {"version": "7.0.0"}
	}}`)
	got, err := readNpmRuntime(dir)
	if err != nil {
		t.Fatal(err)
	}
	want := map[string]string{"a": "1.0.0", "b": "2.1.0"}
	if !reflect.DeepEqual(got, want) {
		t.Fatalf("got %v, want %v", got, want)
	}
}
