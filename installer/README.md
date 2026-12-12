# installer

VOCROZ のインストーラー（WiX Toolset 5.0.2 の Burn バンドルと MSI）の定義です。
構成と判断の理由は [docs/adr/0013-installer-and-updater.md](../docs/adr/0013-installer-and-updater.md) にあります。

| ファイル | 内容 |
| --- | --- |
| `Bundle.wxs` | 配布する exe。WebView2 Runtime の導入、表示言語に合う MSI の実行、アンインストールの選択 |
| `Package.wxs` | ユーザー単位の MSI。起動スタブ、`app-<版>\`、ショートカット、`vocroz://`、アンインストールの確認 |
| `Package.ja-jp.wxl`、`Package.en-us.wxl` | MSI の文字列（ショートカット名、アンインストールの確認の本文など） |
| `theme/` | バンドルの画面（WixStdBA のテーマと、`VocrozTheme.ja-jp.wxl` と `VocrozTheme.en-us.wxl` の文字列） |
| `build.ps1` | インストーラーと更新パッケージを作る。CI と手元で同じ手順 |
| `signing.ps1` | コード署名の差し込み口。証明書が未設定なら署名をスキップする |

## 作り方（Windows）

```powershell
dotnet tool install --global wix --version 5.0.2
wix extension add -g WixToolset.Util.wixext/5.0.2
wix extension add -g WixToolset.BootstrapperApplications.wixext/5.0.2

cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
pwsh installer/build.ps1
```

`out/installer/` に `VOCROZ-Setup-<版>.exe` と更新パッケージ `vocroz-app-<版>.zip` ができます。
途中で、言語ごとの MSI（`vocroz.ja-jp.msi` と `vocroz.en-us.msi`）を作り、それぞれの言語とアンインストールの確認が入っていることを確かめます。

## 言語

画面と MSI の文字列は、Windows の表示言語に合わせて日本語か英語で出します。日本語以外の表示言語では英語です。

- バンドルの画面: 英語の `VocrozTheme.en-us.wxl` を既定の `thm.wxl` に、日本語の `VocrozTheme.ja-jp.wxl` を `1041\thm.wxl` にし、WixStdBA に表示言語で選ばせます。
- MSI: `build.ps1` が言語ごとに MSI を作り、バンドルが表示言語（`UserUILanguageID`）で片方だけを入れます。
- 文字列のキーを足すときは、日本語と英語の両方の `.wxl` に同じキーを足します。

## アンインストール

Windows の「インストールされているアプリ」から削除すると、バンドルの画面が次の順に進みます。

1. 「設定とログを保持する（既定）」か「すべてのアプリデータを削除する」かを選ぶ。
2. 確認の画面で、何を削除するかを見てから「削除する」を押す。
3. セッションの稼働中なら、MSI のカスタムアクション（`apps/updater` の `vocroz-uninstall-actions.dll`）が、
   セッションを終了して削除するかをモーダルで確かめる（既定はキャンセル）。承認すると VOCROZ のプロセスを終了してから削除する。
   表示なしの削除（`/quiet`、`/passive`）では確かめられないので、稼働中なら削除しない。

実機での確かめ方は [docs/testing/installer.md](../docs/testing/installer.md) にあります。

## 署名

署名の名義が決まるまでは未署名で作ります。証明書が届いたら、`signing.ps1` の先頭に書いた環境変数
（`VOCROZ_SIGN_CERT_THUMBPRINT` など）を設定するだけで、実行ファイル、MSI、Burn エンジン、バンドルの順に署名します。
CI では Secrets から同じ環境変数を渡します。

更新マニフェストは Authenticode とは別に Ed25519 で署名します。鍵の生成と署名は `tools/release/` を使い、
公開鍵は CMake の `VOCROZ_UPDATE_PUBLIC_KEY`（現用）と `VOCROZ_UPDATE_BACKUP_PUBLIC_KEY`（予備）に渡してビルドします。
鍵の保管と切り替えの手順は `tools/release/README.md` にあります。
