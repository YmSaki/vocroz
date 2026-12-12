# update

更新に関する判断を持つドメインモジュールです。OS の API は呼ばず、I/O はすべてポート経由で行います。
設計は [docs/adr/0013-installer-and-updater.md](../../docs/adr/0013-installer-and-updater.md) にあります。

## 責務

- セマンティックバージョンのパースと比較（`semantic_version.h`）
- 署名付き更新マニフェストの検証（`manifest_verifier.h`）。Ed25519 と SHA-256 は libsodium。現用と予備の公開鍵のどちらの署名も受け付ける（`docs/adr/0065-update-signing-key-rotation.md`）
- 更新を適用してよいかの判断。セッションの稼働中は適用しない（`update_policy.h`）
- 更新の確認とダウンロードの検証（`update_checker.h`）。期限切れのマニフェストでは更新を判断しない
- 更新トランザクションの実行とロールバック（`update_applier.h`、遷移表は `src/state/`）
- 現行版のポインターファイルの形式とバージョン別フォルダの名前（`install_pointer.h`）
- 起動スタブが起動するバージョンの選択（`launch_selection.h`）
- セッションの稼働を伝える名前付きミューテックスの名前（`session_lock.h`）
- `pa-updater` の終了コード（`updater_exit_code.h`。`pa-updater` と `remote-pa` の契約）
- `remote-pa` から見た確認と適用の判断。起動時と 24 時間ごとの確認、終了コードの解釈、本番中の適用の拒否（`update_monitor.h`）
- アンインストールを進めてよいかの判断。セッションの稼働中だけ利用者に終了を確かめ、確かめられない表示なしのアンインストールは止める（`uninstall_guard.h`）

## ポート（`include/vocroz/update/ports/`）

| ポート | 役割 | 実装 |
| --- | --- | --- |
| `StagedPackage` | ダウンロード済みパッケージの読み込み、展開、破棄 | `apps/updater/src/win/` |
| `InstallLayout` | バージョン別フォルダとポインターファイル | `apps/updater/src/win/` |
| `CodeSignatureVerifier` | Authenticode の検証 | `apps/updater/src/win/` |
| `HealthChecker` | 新しい版の起動確認 | `apps/updater/src/win/` |
| `SettingsBackup` | 設定の退避と復元 | `apps/updater/src/win/` |
| `SessionMonitor` | セッションの稼働の判定 | `apps/updater/src/win/` |
| `UninstallPrompt` | アンインストールの途中で、セッションの終了を利用者にモーダルで確かめる | `apps/updater/src/win/`（MSI のメッセージ） |
| `UpdateSource` | マニフェストとパッケージの取得（HTTPS） | `apps/updater/src/win/` |
| `UpdaterLauncher` | `remote-pa` からの `pa-updater --check` と `--apply --restart` の起動 | `apps/pa-desktop/src/win/` |
| `WallClock` | マニフェストの有効期限の判定に使う現在の UTC の日時（`docs/adr/0057-update-manifest-expiry.md`） | `system_wall_clock.h`（`std::chrono::system_clock`） |

## 依存してよいモジュール

`common` だけです（AGENTS.md 4.2）。外部ライブラリは libsodium を使います。

MSVC では、MSI のカスタムアクション（`apps/updater` の `vocroz-uninstall-actions.dll`）のために、
`session_lock.cpp`、`uninstall_guard.cpp` とその下請けだけを静的な CRT で作った `vocroz_update_static_crt` も作ります。
カスタムアクションは VC++ ランタイムのない環境でも msiexec に読み込まれるので、CRT を静的にリンクする必要があり、
/MD の `vocroz_update` とは一緒にリンクできないためです。
