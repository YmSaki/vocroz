# 0062. 第三者のライセンス表示と、リリースのワークフローと SBOM

- 状態: 採用（2026-12-12）

## コンテキスト

VOCROZ は AGPL-3.0-only で配布し、JUCE、libopus、libsodium など多くの第三者のソフトウェアを実行ファイルに含める。
さらに JUCE は、zlib、libpng、HarfBuzz、FLAC、VST 3 SDK などを自分のソースに同梱している。
インストーラーには Microsoft の WebView2 Evergreen Bootstrapper と VC++ ランタイム、WiX の Burn エンジンも入る。

これまで、ライセンスの一覧は CONTRIBUTING.md の表だけで、配布物にライセンス文を同梱する仕組みも、アプリから確かめる手段もなかった。
BSD、MIT、ISC、zlib、IJG などのライセンスは、バイナリの配布物に著作権表示とライセンス文を含めることを求める。
AGPL は、対応するソースの入手方法を利用者に示すことを求める。

また、配布物を作る手順は `installer/build.ps1` と CI の Windows のジョブにあるが、タグからリリースを作る流れと SBOM はなかった（WBS 2.3.1、6.3.1）。
コード署名の証明書（#193）と更新マニフェストの署名の秘密鍵は、まだ Secrets にない。

決める必要があるのは次の点。

- 第三者のコンポーネントの一覧をどこに 1 つだけ持ち、依存の追加や版の更新で直し忘れないようにするか。
- 配布物とアプリでライセンス文をどう見せるか。
- SBOM の形式と作り方。
- リリースのワークフローの流れと、署名の Secrets がないときの扱い。

## 決定

### 一覧とライセンス文

- 新しいトップレベルのディレクトリ `licenses/` に、配布物に含む第三者のコンポーネントの一覧 `components.json` と、各ライセンス文 `texts/<id>.txt` を置く。
  ライセンス文は、取得するソースの固定した版（コミットかタグ）からそのまま写す。
- 一覧の各コンポーネントは、名前、版、ライセンス（SPDX の識別子。デュアルライセンスなら VOCROZ が選んだもの）、URL、purl、ライセンス文のファイル、出どころを持つ。
  出どころは次のどれか 1 つ。
    - `cmake`: `cmake/*.cmake` の `FetchContent_Declare` の名前と、取得を固定する値（コミット、タグ、`URL_HASH`）。
    - `juce`: JUCE の SBOM（JUCE が `JUCE.spdx.json` として公開しているもの）の SPDXID。
    - `npm`: `ui/package.json` の実行時の依存。
    - `bundled`: 取得の宣言がなく配布物に同梱するもの（VC++ ランタイム、WebView2 の Bootstrapper、Burn エンジン、Vite が成果物に差し込む補助コード）。
- リポジトリにはあるが配布物に含まないもの（GoogleTest、Android 専用の Oboe、有効にしていない ASIO と LV2 など）は、`excluded` に理由と一緒に書く。
- JUCE の SBOM は `licenses/juce/JUCE.spdx.json` に写して置く。JUCE を取得しない Linux の CI でも、同梱物を照合できるようにするため。
- `tools/release` の `go test` が、一覧とリポジトリを照合する。
    - `cmake/*.cmake` のすべての `FetchContent_Declare` が、含めるか除くかのどちらかで一覧にある。含めるものは、固定する値が cmake のファイルにある（版を上げたら一覧も直す）。
    - `cmake/juce.cmake` で `vocroz_juce` にリンクする JUCE のモジュールと、その依存先のモジュールに含まれるすべてのコンポーネントが、一覧にある。版は JUCE の SBOM と一致し、JUCE 本体の版は SBOM の版と一致する。
    - UI の実行時の依存（推移的な依存を含む）が一覧にあり、版は `ui/package-lock.json` と一致する。
    - ライセンス文のファイルがある。古い除外（もう依存にないもの）も報告する。

### 配布物とアプリでの表示

- `go run . notices`（`tools/release`）が、一覧の順にライセンス文を並べた `licenses/THIRD-PARTY-NOTICES.txt` を生成する。生成物もコミットし、テストが一覧との一致を確かめる。
  UI のビルドとインストーラーの作成が、Go を使わずに同じファイルを使えるようにするため。
- CMake の install で、ルートの `LICENSE`（AGPL-3.0 の全文）を `LICENSE.txt` として、`THIRD-PARTY-NOTICES.txt` と一緒に `app\` に置く。MSI と更新パッケージの両方に入る。
- UI は、親機のステータス帯と子機のヘッダーの「このアプリについて」で、非モーダルのパネルを開く。パネルには、バージョン、AGPL で提供していること、対応するソースの入手先（URL とリビジョン）、`THIRD-PARTY-NOTICES.txt` の全文を出す。
    - ライセンス文は Vite の `?raw` で取り込み、別のチャンクにしてパネルを初めて開いたときに読む。起動時の読み込みを増やさないため。
    - WebView の中でリンクを開くと埋め込んだ UI から離れてしまうので、URL は選択してコピーできる読み取り専用の欄に出す。
- ソースの入手先は CMake のキャッシュ変数 `VOCROZ_SOURCE_URL`（既定は GitHub のリポジトリ）、リビジョンは `VOCROZ_SOURCE_REVISION`（既定は GitHub Actions の `GITHUB_SHA`、手元のビルドでは空）で決め、生成する `version.h` に入れる。
  `webui` のホストが、すべての窓の初期化データとして UI に渡す。フォークして配布する人が、ソースの入手先を自分のリポジトリに変えられるようにするため。

### SBOM

- 形式は CycloneDX 1.6 の JSON とする。外部サービスも鍵も使わず、`tools/release` の Go（標準ライブラリだけ）で `licenses/components.json` から生成する（`go run . sbom`）。
  ビルドしたバイナリを走査するツールは、FetchContent でソースから取り込んだ C++ のライブラリや JUCE の同梱物を見つけられないため。一覧はテストで網羅を確かめているので、同じ一覧から作れば SBOM の漏れも同じテストで防げる。
- SBOM の `metadata.component` は VOCROZ 自身（版、リビジョン、AGPL-3.0-only）とし、一覧の各コンポーネントを `components` に入れる。

### リリースのワークフロー

- `.github/workflows/release.yml` を、タグ（`v*`）の push と手動実行で動かす。手順は次のとおり。
    1. タグの版とルートの `CMakeLists.txt` の `project()` の版が一致することを確かめる（手動実行では `project()` の版を使う）。
    2. 第三者の一覧の照合（`go run . notices -check`）を通す。
    3. UI をビルドし、Windows で C++ をビルドしてテストする。
    4. `installer/build.ps1` でインストーラーと更新パッケージを作る。
    5. SBOM を作る。
    6. 更新マニフェストの秘密鍵が Secrets にあれば、マニフェストを署名して作る。
    7. GitHub Release のドラフトを作り（同じタグのドラフトがあれば添付を置き換え）、成果物を添付する。
- 公開はドラフトを確かめた人が手で行う。ワークフローは公開しない。署名や更新フィードの確認を人が済ませてから公開するため。
- コード署名は `installer/signing.ps1` の環境変数を Secrets から渡す。Secrets がなければ署名を飛ばし、ワークフローの警告（`::warning::`）と Release の本文に「未署名」と書く。
  更新マニフェストの署名も同じで、秘密鍵の Secret がなければマニフェストを作らずに警告を出す。Secrets を登録すれば、ワークフローを変えずに署名が有効になる。
- AGPL の対応するソースは、GitHub がタグに自動で付けるソースのアーカイブで提供する。

## 理由

- 一覧を 1 か所に持ち、取得の宣言（cmake、JUCE の SBOM、npm のロックファイル）とテストで照合すれば、依存の追加や版の更新でライセンス表示を直し忘れることがない。CONTRIBUTING.md の表は人が読む概要として残す。
- JUCE の同梱物は JUCE 自身の SBOM が正本で、モジュールの依存関係も書かれている。リンクするモジュールから依存をたどれば、使っていないモジュールの同梱物を除き、使うものを漏らさずに済む。
- 生成物をコミットすれば、UI とインストーラーの作成に Go を足さずに済み、差分で変更をレビューできる。
- CycloneDX は SBOM の標準の 1 つで、JSON のスキーマが小さく、標準ライブラリだけで生成できる。
- ドラフトに止めれば、署名がないまま誤って公開することがない。署名の手順を飛ばすときに警告を出せば、未署名の成果物だと分かる。

## 結果

- 依存を足すか版を上げる PR は、`licenses/components.json` とライセンス文を直し、`tools/release` で `go run . notices` を実行して生成物を更新する必要がある。直し忘れると CI の「Release tools (Go)」が失敗する。
  UI の実行時の依存（Preact）を上げる Dependabot の PR も同じで、一覧の版を直す必要がある。
- JUCE を上げるときは、`licenses/juce/JUCE.spdx.json` を新しい版の JUCE から写し直す。
- AGENTS.md 3.2 のトップレベルのディレクトリと 5.1 の配置表に `licenses/` を追記する。
- 映像の外部出力で libsrt と Mbed TLS を取得するようになったら、同じテストが一覧への追加を求める。
- コード署名（#193）と更新マニフェストの秘密鍵の Secrets の登録、配布先の決定（WBS 5.5.3）は、それぞれの作業で行う。
