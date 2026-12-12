# licenses

VOCROZ の配布物（インストーラーと更新パッケージ）に含む、第三者のソフトウェアの一覧とライセンス文です。
決定と理由は [docs/adr/0062-third-party-notices-and-release.md](../docs/adr/0062-third-party-notices-and-release.md) にあります。

| ファイル | 内容 |
| --- | --- |
| `components.json` | 配布物に含むコンポーネントの一覧（正本）と、含めないものの理由（`excluded`） |
| `texts/<id>.txt` | 各コンポーネントのライセンス文。取得するソースの固定した版から写す |
| `juce/JUCE.spdx.json` | JUCE が公開している SBOM の写し。JUCE に同梱されたライブラリの照合に使う |
| `THIRD-PARTY-NOTICES.txt` | 生成物。インストール先の `app-<版>\` と、アプリの「このアプリについて」で表示する |

## 依存を足すか版を上げたとき

1. `components.json` のコンポーネントを足すか、`version`、`pin`、`purl` を直す。ライセンス文が変わったら `texts/` も取り直す。
   配布物に含めないもの（テストだけで使うものなど）は、`excluded` に理由を書く。
2. JUCE を上げたときは、新しい版の `JUCE.spdx.json` を `juce/` に写し直す。
3. `tools/release` で `go run . notices` を実行し、`THIRD-PARTY-NOTICES.txt` を作り直す。

`tools/release` の `go test`（CI の「Release tools (Go)」）が、一覧と `cmake/*.cmake`、リンクする JUCE のモジュール、
`ui/package-lock.json` を照合し、漏れや古い版があれば失敗します。
