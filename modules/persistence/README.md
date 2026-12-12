# persistence

設定、ログ、秘密情報をディスクに保存するアダプターのモジュールです。依存してよいのは `session` と `common` です（AGENTS.md 4.2）。
置き場所、保存の手順、伏せる規則は `docs/adr/0027-persistence.md` で、親機の設定に足したルーティングの欄の形は `docs/adr/0033-routing-persistence.md` で、SRTP 外部出力の欄と鍵の保存は `docs/adr/0040-srtp-external-output.md` で、プラグインのスキャンの記録は `docs/adr/0042-plugin-insert.md` で決めています。

## 責務

- `session::SettingsStore` の実装。親機と子機の設定を `--data-dir` の JSON ファイルにアトミックに保存し、1 世代のバックアップを残す。本体が壊れていればバックアップから読む。親機の挿入のプラグインの状態は、同じ手順で `<data-dir>/plugin-states.json` に分けて保存する（`docs/adr/0042-plugin-insert.md`）
- `session::PluginCatalogStore` の実装。プラグインのスキャンの記録を `<data-dir>/plugin-catalog.json` にアトミックに保存する。スキャンし直せば作り直せるので、バックアップは取らない
- `common::Logger` の実装。`<data-dir>/logs` のファイルに 1 件 1 行で書き、大きさでローテーションする（既定 10MB × 5）
- ログと診断レポートの秘密情報（鍵、トークン、招待コード）と個人情報（グローバルな IP アドレス、ユーザー名、セッション名、バスと出力の名前）の伏せ字。診断レポートでは、外部出力と映像の外部出力の宛先のホスト名、映像の外部出力の stream ID、子機の MIDI 入力ポートの ID も伏せる
- マスキング済みの診断レポートの書き出し。`<data-dir>/diagnostics` に作成の日時の名前で書き、最新の 5 件だけを残す。クラッシュダンプは名前と大きさの一覧だけを入れ、中身は入れない（`docs/adr/0061-diagnostic-report-from-ui.md`）
- `session::SecretStore` の実装。秘密情報（静的秘密鍵、SRTP 外部出力の鍵、映像の外部出力の SRT の passphrase）を DPAPI で暗号化して `<data-dir>/secrets` に保存する（Windows だけ）。映像の外部出力の宛先などの設定は親機の設定の `video_output` の欄に置き、passphrase は設定ファイルに書かない
- クラッシュダンプ。未処理の例外で `<data-dir>/crash/<プロセス名>-YYYYMMDD-HHMMSS-<pid>.dmp` に最小限のミニダンプ（`MiniDumpWithDataSegs`）を書き、プロセス名ごとに最新の 5 件だけを残す（Windows だけ。`docs/adr/0008-runtime-behavior.md`）。`pa-engine` と `remote-pa`（親機モードと子機モード）が同じ規則で使う

設定値の意味づけ（既定値、値の範囲、起動時のミュート）は `session` が持ちます。

## 公開 API

| ヘッダー | 内容 |
| --- | --- |
| `vocroz/persistence/factories.h` | `make_json_settings_store()`、`make_json_plugin_catalog_store()`、`make_rotating_file_logger()`、`make_dpapi_secret_store()`（Windows だけ）、`log_directory()`、`crash_dump_directory()`、`diagnostic_report_directory()` |
| `vocroz/persistence/log_options.h` | `LogOptions`（ログの出力先、ファイル名、重要度、上限） |
| `vocroz/persistence/crash_dump_handler.h` | `install_minidump_crash_handler()`（Windows だけ）。置き場所は `factories.h` の `crash_dump_directory()` |
| `vocroz/persistence/crash_dump_names.h` | `crash_dump_file_prefix()`、`is_crash_dump_name()`（ダンプのファイル名の規則。`pa-engine` の前回の異常終了の判定も使う。`docs/adr/0052-engine-lost-and-unclean-exit.md`） |
| `vocroz/persistence/diagnostic_report.h` | `write_diagnostic_report()`、`create_diagnostic_report()`、`DiagnosticReportInput`、`DiagnosticReportError` |
| `vocroz/persistence/constants.h` | 設定ファイルの名前（`kHostSettingsFileName`、`kClientSettingsFileName`、`kSettingsFileNames`）。`pa-updater` が更新の前に退避する |

## ソースの構成

| パス | 内容 |
| --- | --- |
| `src/atomic_file.{h,cpp}` | 一時ファイル → フラッシュ → 置き換えの保存と 1 世代のバックアップ |
| `src/settings_codec.{h,cpp}` | 設定ファイルの JSON の変換（信頼境界） |
| `src/settings_migration.{h,cpp}` | 設定ファイルの形式のバージョンの移行関数の列と、現行のバージョンまでの移行（docs/adr/0027-persistence.md） |
| `src/json_settings_store.{h,cpp}` | `SettingsStore` の実装 |
| `src/plugin_state_codec.{h,cpp}` | プラグインの状態の JSON の変換（信頼境界） |
| `src/detail/base64_utils.{h,cpp}` | プラグインの状態を JSON に載せる Base64 |
| `src/plugin_catalog_codec.{h,cpp}` | スキャンの記録の JSON の変換（信頼境界） |
| `src/json_plugin_catalog_store.{h,cpp}` | `PluginCatalogStore` の実装 |
| `src/rotating_file_logger.{h,cpp}` | `Logger` の実装 |
| `src/secret_masker.{h,cpp}` | 伏せ字の規則 |
| `src/secret_file_store.{h,cpp}`、`src/data_protector.h` | `SecretStore` の実装と、暗号化の境界 |
| `src/diagnostic_report.cpp` | 診断レポート |
| `src/detail/durable_io.h` | ディスクまで書き切る 2 つの操作。実装は `src/win/win32_durable_io.cpp` と `src/posix/posix_durable_io.cpp`（Linux の CI のテスト用） |
| `src/win/dpapi_data_protector.{h,cpp}` | DPAPI による暗号化 |
| `src/crash_dump_retention.{h,cpp}` | 消す古いダンプの選び方（名前の規則は `crash_dump_names.h`） |
| `src/win/minidump_crash_handler.cpp` | 未処理の例外でミニダンプを書くハンドラー |

## スレッド

`SettingsStore`、`SecretStore`、診断レポートはコントロールスレッドから呼びます。ファイル I/O でブロックします。
`PluginCatalogStore` は `pa-engine` のスキャンのスレッドから呼びます。
`Logger::log()` はオーディオスレッド以外のどのスレッドからも呼べます（内部で排他します）。

## テスト

`tests/` の単体テストは、一時フォルダの実際のファイルで、書き込み途中の中断や壊れたファイルを再現します。
`json_settings_store_test.cpp` は、壊れた設定から `HostSession` と `ClientSession` を起動し、全ミュートで始まることを確かめます。
DPAPI のテスト（`dpapi_data_protector_test.cpp`）は Windows の CI でだけ動きます。
