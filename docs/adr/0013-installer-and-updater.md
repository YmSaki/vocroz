# 0013. インストーラー、pa-updater、起動スタブの構成

- 状態: 採用（2026-11-07）。更新マニフェストの形式は ADR-0057 で更新（有効期限 `expires` を加えた `format=2`）。埋め込む公開鍵は ADR-0065 で更新（現用と予備の 2 つ）

## コンテキスト

`docs/adr/0004-side-by-side-updates.md` で、更新はバージョン別フォルダの切り替えで行い、初回導入とアンインストールは WiX Burn バンドルで行うと決めた。
実装に入るには、次の点を決める必要がある。

- 更新の判断（マニフェストの検証、本番中のブロック、ロールバックの判定）をどこに置くか。AGENTS.md は `apps/` にビジネスロジックを置かないと定めている。
- 更新マニフェストの形式と、Ed25519 と SHA-256 の実装に使うライブラリ。
- 「現行版」を指す仕組みと、固定の起動スタブの振る舞い。
- `pa-updater` の引数（`docs/adr/0007-launch-interface.md` で P5 に先送りした）。
- コード署名の名義が未決のまま、署名なしで配布の仕組みを通す方法。

## 決定

### モジュールとディレクトリ

- 新しいドメインモジュール `update` を作る。責務は、セマンティックバージョン、更新マニフェストの検証、更新の適用可否の判断（本番中のブロック）、更新トランザクションのステートマシンとロールバックの判定、「現行版」を指すポインターファイルの形式、起動するバージョンの選択。依存してよいのは `common` だけ。
- 起動スタブを `apps/launcher/`（実行ファイル `vocroz.exe`）として追加する。ショートカットと URL スキーム `vocroz://` は、`remote-pa.exe` ではなくこのスタブを指す。
- インストーラーの定義（WiX）を `installer/` に、リリース作業用のツール（鍵の生成とマニフェストの署名）を `tools/release/` に置く。

### 更新マニフェスト

- テキスト形式の `key=value` の行で書く。`format`、`product`、`version`、`url`、`sha256`、`size`、`publisher` の 7 つのキーを、この順に 1 回ずつ書き、最後の行を `signature=<128 桁の 16 進数>` とする。
- 署名は、`signature=` 行より前のすべてのバイトに対する Ed25519 の署名とする。JSON にしないのは、署名対象のバイト列を正規化なしで一意に決めるためと、JSON ライブラリの導入（F2）を待たずに済ませるため。
- `url` は `https://` だけを受け付ける。`version` は現在のバージョンより新しいものだけを受け付ける（ダウングレード攻撃の防止）。`size` には上限を設ける。
- 公開鍵はビルド時に CMake のキャッシュ変数 `VOCROZ_UPDATE_PUBLIC_KEY`（64 桁の 16 進数）で埋め込む。空のときは、すべてのマニフェストを拒否する（フェイルセーフ）。予備の公開鍵（`VOCROZ_UPDATE_BACKUP_PUBLIC_KEY`）と鍵の切り替えは ADR-0065 で加えた。
- Ed25519 と SHA-256 には libsodium を使う。AGENTS.md 4.2 の外部ライブラリの表で、libsodium の使用範囲に `update` を加える。暗号プリミティブを自作しない規則（AGENTS.md 6.4）と、すでに `transport` が採用しているライブラリに合わせるため。

### 更新パッケージと Authenticode

- 更新パッケージは、`app-x.y.z\` の中身をまとめた ZIP ファイルとする。展開には Windows 10 1803 以降に標準で入っている `%SystemRoot%\System32\tar.exe` を使い、ライブラリを増やさない。
- ZIP には Authenticode の署名を付けられないので、パッケージ全体の改ざんはマニフェストの SHA-256 で検出し、展開した `.exe` と `.dll` の Authenticode を個別に検証する。自分たちの実行ファイル（`remote-pa.exe`、`pa-engine.exe`、`pa-updater.exe`）は、署名者の証明書の名前（CN）が `publisher` と一致することまで確かめる。同梱する VC++ ランタイムなど他社が署名した DLL は、信頼できる署名があることだけを求める。
- マニフェストの `publisher` が空なら、Authenticode の検証を省く（署名証明書が届くまでの期間）。`publisher` はマニフェストの署名の対象なので、攻撃者が空に書き換えることはできない。証明書が届いたら、`publisher` に証明書の名前を入れるだけで検証が有効になる。

### 現行版の切り替えと起動スタブ

- インストール先は `%LOCALAPPDATA%\Programs\VOCROZ\` に固定する（ユーザー単位、管理者権限なし）。
    - `vocroz.exe`: 起動スタブ（インストーラーが置き、更新では書き換えない）
    - `app-x.y.z\`: バージョンごとのフォルダ（`remote-pa.exe`、`pa-engine.exe`、`pa-updater.exe`、VC++ ランタイム）
    - `current.txt`: 現行版と直前の版を指すポインターファイル（`pa-updater` だけが書く）
- 起動スタブは、ポインターファイルの現行版と、スタブ自身のバージョン（インストーラーが入れた版）のうち新しい方を先に試し、起動できなければ直前の版を試す。インストーラーで新しい版を上書き導入したとき、古いポインターに引きずられないようにするため。
- スタブは受け取ったコマンドラインをそのまま `remote-pa.exe` に渡し、待たずに終了する。引数の解釈は `remote-pa` だけが行う（`docs/adr/0007-launch-interface.md`）。
- ポインターファイルは一時ファイルに書いてから置き換える。古い版は直前の 1 つだけ残す。

### pa-updater の引数と流れ

| 引数 | 意味 |
| --- | --- |
| `--check` | 更新マニフェストとパッケージを `<データフォルダ>\updates\` にダウンロードし、検証する。セッション中でも実行してよい |
| `--apply` | 検証済みのパッケージを適用する。`remote-pa` が「更新して再起動」の操作を受けたときだけ渡す |
| `--restart` | `--apply` の成功後に起動スタブを起動する |
| `--install-dir=<パス>`、`--data-dir=<パス>` | 既定（上記のインストール先と `%LOCALAPPDATA%\VOCROZ\`）を変える。検証と自動テスト用 |
| `--version` | バージョンを表示して終了する |

- `--apply` は次の順に進める。どこかで失敗したら、それまでの変更を戻して終了する。
    1. セッションが稼働中なら、何も変えずに終了する（本番中のブロック）。
    2. マニフェストとパッケージ（SHA-256）を検証し直す。
    3. 設定ファイルをバックアップする。
    4. パッケージを `app-x.y.z\` に展開し、Authenticode を検証する。
    5. 新しい版の各実行ファイルを `--version` で起動し、期待するバージョンを返すか確かめる（起動確認）。
    6. ポインターファイルを切り替え、直前の版より古い版を削除する。
- 起動確認に失敗したら、展開したフォルダを削除し、設定をバックアップから戻し、ポインターは切り替えない。
- 「セッションが稼働中」は、`pa-engine` がセッションの稼働中に保持する名前付きミューテックスの有無で判定する。名前は `update` の公開ヘッダーで 1 か所に定義し、`pa-engine` の組み立て（E1）で同じ関数を使う。
- 終了コード: 0 適用または更新なし、1 致命的なエラー、2 引数の誤り、10 更新あり（`--check`）、20 セッション中のため適用しない、21 検証に失敗してパッケージを破棄した、22 起動確認に失敗してロールバックした。
- 更新ファイルの適用中に旧版のファイルは書き換えないので、旧版のプロセスの終了を待たずに適用できる。

### インストーラーとアンインストーラー

- WiX Toolset 5.0.2 を使う。v6 以降は配布バイナリの利用条件（Open Source Maintenance Fee）が加わったため、MS-RL だけで使える 5 系に固定する。WiX はビルドツールで、バンドルに入る Burn エンジンは製品とは別のプログラムとして同梱される（単なる集合）ため、AGPL の製品と組み合わせて配布できる。
- MSI はユーザー単位（`Scope="perUser"`）で、起動スタブ、`app-x.y.z\`、スタートメニューの 2 つのショートカット（「VOCROZ（親機）」と「VOCROZ（子機）」）、`HKCU\Software\Classes\vocroz` を入れる。
- VC++ ランタイムは、CMake の `InstallRequiredSystemLibraries` でアプリのフォルダに同梱する（app-local 配置）。管理者権限の要る再頒布パッケージは使わない。
- WebView2 Evergreen Runtime は、Microsoft の Evergreen Bootstrapper をバンドルに入れ、未導入の場合だけユーザー単位で導入する。アンインストールでは削除しない（他のアプリと共有するため）。
- アンインストールでは、Burn の画面で「設定とログを保持する（既定）」か「すべてのアプリデータを削除する」かを選ぶ。全削除は確認の画面を経てから実行する。どちらの場合も、`pa-updater` が追加した `app-x.y.z\` とポインターファイルを含め、インストール先は丸ごと削除する。
- 署名は `installer/sign.ps1` の 1 か所で行う。署名用の証明書が設定されていなければ何もしない。CI は未署名のインストーラーを成果物として出し、証明書が届いたらこのスクリプトと CI の Secrets を設定するだけで署名を差し込めるようにする。

## 理由

- 更新の判断を `update` に集めれば、OS なしで Linux の CI から単体テストできる。`apps/updater` と `apps/launcher` は、Windows のアダプターと組み立てだけを持つ。
- 判断と I/O を分けると、ロールバックの判定と本番中のブロックをフェイクで決定的に試験できる。
- テキスト形式のマニフェストと `tar.exe` によって、ライブラリを増やさずに配布の仕組みを先に通せる。

## 結果

- AGENTS.md の 2.1、3.2、3.3、4.2 の表に `update`、`apps/launcher`、`installer/`、`tools/release/` を追記し、`cmake/DependencyRules.cmake` に `update` を加える。
- アンインストール時にセッションが稼働中なら確認を出す要件と、`remote-pa` からの `--check` と `--apply` の呼び出し、`pa-engine` のセッション中ミューテックスは、アプリの組み立て（E1、E2）で接続する。
- 実際に署名した 2 つのビルドでの更新試験は、署名証明書が届いてから行う。

## 追記: remote-pa からの確認と適用（Issue #175、2026-12-12）

### コンテキスト

`remote-pa` から `pa-updater --check` と `--apply --restart` を呼ぶ部分は、アプリの組み立てに先送りしていた。
`control-protocol` の `SessionEntity.update_available`（`SessionInfo::update_available`）は、誰も値を入れないまま常に null だった。
エンジン主権（AGENTS.md 1.1）では正となる状態をエンジンだけが持つが、`pa-updater` を起動するのは `remote-pa` で、子機モードには `pa-engine` がない。
そのため、更新の状態を `pa-engine` に持たせると、子機モードで同じ表示と操作を作れない。

### 決定

- **更新の状態の正本は `remote-pa` が持つ。** 親機モードと子機モードの両方で、`remote-pa` が UI 側の経路を `UpdateGate`（`apps/pa-desktop/src/update_gate.{h,cpp}`）で包む。
  親機モードでは、窓をまとめた経路と `pa-engine` への中継の間に置く。子機モードでは、画面の経路と子機ロジック（`ClientRuntime`）の間に置く。
  UI から見ると、更新の状態もエンジンの 1 つの entity として届く。UI はこれまでどおり、コマンドを送り、ACK の後に届く状態で表示を変える。
- **`SessionInfo::update_available` は削除する。** 代わりに entity `"update"`（`UpdateInfo`: `state`、`available_version`、`last_check`）を加え、`update_updated` で知らせる。
  `state` は `IDLE`、`CHECKING`、`APPLYING`、`last_check` は `UP_TO_DATE`、`AVAILABLE`、`REJECTED`、`FAILED` とする。
  `UpdateGate` は UI の `hello` を奥へ渡した後に、今の状態を `update_updated` で送る（スナップショットには入れない）。
- **コマンドは `check_update` と `apply_update` の 2 つ（対象は `"update"`）。** `UpdateGate` が受けて Ack か Reject を返し、`pa-engine` と子機ロジックには渡さない。
  `expected_revision` が今の revision と違えば `REVISION_CONFLICT` で拒否する。
  確認中か適用中、適用できる更新がないとき、セッションの稼働中の適用は `INVALID_STATE` で拒否する。`pa-updater` を起動できなければ `ENGINE_ERROR` で拒否する。
- **「セッションの稼働中」は、奥から UI へ流れるメッセージで判断する。** 親機はセッションの状態が `IDLE` 以外のとき、子機は接続の状態が `DISCONNECTED` と `FAILED` 以外のときを稼働中とする。
  親機の基準は、`pa-engine` がセッション中ミューテックスを持つ条件（IDLE 以外、`docs/adr/0028-engine-assembly.md`）に合わせる。
  最初のスナップショットが届くまでと、`pa-engine` との接続が切れてからつなぎ直すまでは、稼働中とみなす（フェイルセーフ）。
  `pa-updater --apply` も、これまでどおりミューテックスで本番中の適用を止める。子機モードにはミューテックスがないので、子機の本番中の適用は `remote-pa` の判断だけで止める。
- **いつ確認し、終了コードをどう読み、適用を受け付けるかは `update` の `UpdateMonitor` に置く。** `pa-updater` の起動は、`update` のポート `UpdaterLauncher` 経由で行う。実装は `apps/pa-desktop/src/win/win32_updater_launcher.{h,cpp}` で、テストでは `FakeUpdaterLauncher` に差し替える。
    - 起動時に 1 回確認し、その後は 24 時間ごとに確認する。手動の確認をしたら、次の自動の確認はそこから 24 時間後にする。`pa-updater` を起動できなくても、次の自動の確認は 24 時間後にする。
    - `--no-update-check` では自動の確認だけを止め、手動の確認と適用はできるようにする。
    - 終了コードは次のように読む。0 は最新で、知っている版を消す。10 は更新ありで、標準出力の 1 行目の版を記録する（版を読めなければ確認の失敗として扱う）。21 は検証の失敗で、知っている版を消す（`pa-updater` がパッケージを捨てているため）。それ以外は確認の失敗で、前に検証した版は残す（パッケージが残っているため）。
- **`pa-updater --check` は、終了コード 10 のときに、検証済みのマニフェストの版を標準出力の 1 行目に書く。** `remote-pa` は公開鍵を持たず、署名のないデータもパースしないので、版は `pa-updater` から受け取る。
  終了コードの定義は `update` の公開ヘッダー `vocroz/update/updater_exit_code.h` に移し、`pa-updater` と `remote-pa` の両方がここを引く。
- **確認の結果は通知（notice）でも知らせる。** 新しい版が見つかったら `update_available`（版の値つき）を出す。同じ版を 24 時間ごとに見つけても、出し直さない。
  手動の確認では、最新なら `update_up_to_date`、検証や通信に失敗したら `update_check_failed` を出す。自動の確認の失敗は、状態（`last_check`）に残すだけで通知しない。
- **適用は `pa-updater --apply --restart --data-dir=<remote-pa と同じ> -- <再起動の引数>` を起動してから、`remote-pa` を終える。**
  再起動の引数は、同じモード（`--client`）、データフォルダ、表示言語、ログの段階、`--no-update-check`、ランデブーサーバーを引き継ぐ。招待（`--join`）は引き継がない。
  確認の `pa-updater` にも同じデータフォルダを渡す。`pa-updater` が見るセッション中ミューテックスの名前は、データフォルダから決まるためである。
- UI では、更新があれば「更新して再起動」を、なければ「更新を確認」を出す（親機はステータス帯、子機はヘッダー）。確認中は「確認中…」、適用を受け付けたら「更新しています…」にする。表示は ACK の後に届く状態で変える。
  セッション中の適用が `INVALID_STATE` で拒否されたら、「セッションの終了後に適用できる」ことをトーストで知らせる。

### 理由

- 更新の状態を `remote-pa` に持たせれば、親機モードと子機モードで同じ `UpdateGate`、同じメッセージ、同じ画面の部品を使える。`pa-engine` に持たせると、子機モードのためにもう 1 つ別の経路が要る。
- UI から見て entity とコマンドの形をほかの状態とそろえれば、ACK の後に表示を変える規則（エンジン主権の UI 側の約束）をそのまま守れる。
- 確認の時刻、終了コードの解釈、適用の可否を `update` の純粋なクラスに置けば、Linux の CI からフェイクのランチャーと時計で単体テストできる。`apps/` に判断を置かない規則（AGENTS.md 3.2）にも合う。

### 結果

- `modules/update/tests/update_monitor_test.cpp` で、確認の時刻、終了コードごとの解釈、本番中と確認中の適用の拒否を確かめる。`apps/pa-desktop/tests/update_gate_test.cpp` で、終了コードごとに UI へ送る状態と通知、Ack と Reject、ほかのメッセージの素通しを確かめる。
- `SessionInfo` から `update_available` を除いたので、`session_updated` と `mixer_snapshot` の JSON の形が変わる。UI と `pa-engine` は同じ版で配るので、版をまたいだ互換は考えない。
- 親機モードで適用すると、`remote-pa` は終わるが、IDLE の旧版の `pa-engine` は自動終了（30 秒）まで残る。その間に新しい版の `remote-pa` が起動すると、旧版のエンジンにつながる。版の違うエンジンにつながらないようにする仕組みは、別の Issue で扱う。
- 確認の `pa-updater` が終わらない場合（通信が止まったままなど）の打ち切りは設けていない。その間は手動の確認と適用ができない。WinHTTP の既定の時間切れ（接続 60 秒、送受信 30 秒）で通信が止まれば終わる前提とする。

## 追記: インストーラーの英語と、アンインストールの確認（Issue #245、#246、2026-12-12）

### コンテキスト

- バンドルの画面と MSI の文字列（ショートカット名など）は日本語だけだった。UI の言語の要求は「日本語は必須、英語はできる範囲、初期の言語は OS の表示言語」である。
- 仕様は、セッションの稼働中にアンインストールが呼ばれたときだけ、モーダルダイアログで終了を確かめることを求めている。この確認は、上の「結果」でアプリの組み立てに先送りしたまま、どこにもつないでいなかった。
- 「すべてのアプリデータを削除する」は、チェックボックスと注意書きだけで、確認の画面を経ずに実行していた。
- WixStdBA は、テーマのページの切り替えと、MSI から届いたメッセージ（警告と利用者向けのメッセージ）のメッセージボックスは出せるが、任意の条件でモーダルの確認を出す仕組みを持たない。
  出すには BAFunctions の DLL を書く必要があり、それには WiX の `balutil`（MS-RL）を製品のコードと一緒にリンクすることになる。

### 決定

**言語**

- バンドルの画面は、英語の `theme/VocrozTheme.en-us.wxl` を既定の `thm.wxl`（`LocalizationFile`）に、日本語の `theme/VocrozTheme.ja-jp.wxl` を `1041\thm.wxl` のペイロードにする。
  WixStdBA は利用者の表示言語の LCID のフォルダを先に探すので、日本語の Windows だけが日本語になり、それ以外は英語になる。
- MSI は `build.ps1` が言語ごとに作る（`vocroz.ja-jp.msi` と `vocroz.en-us.msi`）。文字列は `Package.<culture>.wxl`、MSI の言語とコードページは `build.ps1` がプリプロセッサーの変数で渡す。
  バンドルは 2 つの MSI を持ち、`InstallCondition` の `UserUILanguageID = 1041` で片方だけを入れる。画面の言語と同じく利用者の表示言語で決まるので、画面とショートカット名の言語がそろう。
- 2 つの MSI の `UpgradeCode` は共通にする。言語が違っても同じ製品で、表示言語を変えて入れ直したときは、メジャーアップグレードか Burn の `InstallCondition` で、もう一方の言語の MSI が削除される。
- 言語の変換（トランスフォーム）を埋め込んだ 1 つの MSI にはしない。Burn は言語のトランスフォームを自動では適用せず、`TRANSFORMS` を渡す方法は修復や削除での扱いを実機でしか確かめられないため。
  代わりに、インストーラーの大きさのうち MSI の分がほぼ 2 倍になる（2026-12 時点で、バンドルは約 14 MB から 30 MB 弱になる見込み）。

**全削除の確認**

- アンインストールの画面を「選ぶページ（`UninstallOptions`）→ 確認のページ（`UninstallConfirm`）→ 削除」の順にする。確認のページは、選んだ内容（設定とログを残すか、すべて削除して元に戻せないか）を示し、「削除する」を押したときだけ実行する。
- 確認のページの本文は、ページを表示するときの `DeleteUserData` で切り替える。選ぶページを離れた後の値なので、表示した内容と実行する内容がずれない。
- メッセージボックスではなく画面にするのは、上のとおり WixStdBA が任意の確認のモーダルを出せないため。インストーラーの窓の中の操作で、「削除する」を明示的に押さない限り進まない点は、モーダルの確認と同じ役割を果たす。
  確認のページでは「戻る」を Tab の順で先に置き、取り消す側を先に選べるようにする。

**稼働中のセッションの確認**

- MSI の即時実行のカスタムアクション `VocrozConfirmUninstall`（`vocroz-uninstall-actions.dll`）を、`InstallValidate` の前に置く。条件は `REMOVE~="ALL" AND NOT UPGRADINGPRODUCTCODE`（メジャーアップグレードで古い版を消すときは確かめない）。
- 判断は `update` の `UninstallGuard` に置く。セッションの判定は既存の `SessionMonitor`（`pa-updater` と同じ、`pa-engine` のセッション中ミューテックスのアダプター）を使い、確認は新しいポート `UninstallPrompt` で行う。
    - 稼働していなければ、確認を出さずに続ける（確認を出すのは稼働中だけ）。
    - 稼働中で、バンドルが全画面の UI なら、確認を出す。実装（`MsiUninstallPrompt`）は MSI の `INSTALLMESSAGE_USER` として OK とキャンセルのメッセージを送り、WixStdBA がインストーラーの窓を親にしたモーダルのメッセージボックスで出す。既定のボタンはキャンセルにする。
    - 承認されたら、インストール先の実行ファイルから起動したプロセス（`remote-pa`、`pa-engine`、`pa-video` など）を終了させてから続ける。終了させないと、使用中のファイルのために削除が再起動待ちになるため。
    - 取り消されたら `ERROR_INSTALL_USEREXIT` で終え、何も削除しない。
    - 表示なしのアンインストール（`/quiet`、`/passive`）では確かめられないので、稼働中なら削除しない（`ERROR_INSTALL_FAILURE`）。本番中の音を黙って止めるより、削除しない側に倒す。
- 全画面の UI かどうかは、バンドルが `WixBundleUILevel` を MSI のプロパティ `VOCROZ_BUNDLE_UI_LEVEL` で渡して判断する。Burn の下では MSI 自身の `UILevel` は常に「UI なし」だからである。バンドルを通さずに msiexec で削除したときは、MSI の `UILevel` で判断する。
- 確認の本文は MSI のプロパティ `VocrozSessionActivePrompt` に、MSI の言語の `.wxl` で入れる。
- DLL は `apps/updater` に置く。セッションの判定とデータフォルダの解決に、`pa-updater` と同じアダプター（`src/win/mutex_session_monitor`、`src/win/known_paths`）を使えるため。
- DLL は CRT を静的にリンクする。MSI のバイナリとして一時フォルダに取り出され、VC++ ランタイムのない環境でも msiexec に読み込まれるためである。
  /MD のモジュールとは一緒にリンクできないので、`update` と `common` は、DLL が使うソースだけを静的な CRT で作った `vocroz_update_static_crt` と `vocroz_common_static_crt` も MSVC で作る。
- DLL は利用者の PC には置かない。CMake の install の既定には入れず、`build.ps1` がコンポーネント `uninstall_actions` を指定して取り出し、署名してから MSI に埋め込む。
- WiX の `util:CloseApplication` の `PromptToContinue` は使わない。プロセス名で判定するのでセッションの有無を見分けられず、ボタンが「中止、再試行、無視」で既定が「無視」（続ける）だからである。

### 理由

- 言語ごとの MSI と `InstallCondition` は、Burn が実行時に特別な扱いをしない素直な構成で、修復と削除の動きを Burn の既定の規則で説明できる。
- 確認の判断を `update` に置けば、稼働していない、承認、取り消し、表示なしの 4 つの場合を Linux の CI でフェイクを使って確かめられる。
- MSI のカスタムアクションは Windows SDK の `msi.lib` だけで書けるので、WiX のライブラリ（MS-RL）を製品のバイナリにリンクせずに済む。

### 結果

- `modules/update/tests/uninstall_guard_test.cpp` で判断を確かめる。`build.ps1` は、作った 2 つの MSI の `ProductLanguage`、確認の本文、カスタムアクションの登録を読み、なければ失敗する。CI の Windows (MSVC) と release のワークフローで、この確かめを通ったインストーラーだけができる。
- 画面と確認の実機での確かめ方は `docs/testing/installer.md` に書く。
- 子機モードには `pa-engine` のミューテックスがないので、子機の接続中は「稼働中」と判定しない。子機が動いたまま削除すると、MSI の使用中のファイルの確認（WixStdBA の画面）が出る。子機の接続中も確かめるには、子機モードでも稼働を示す仕組みが要る。
- 判定するのは既定のデータフォルダ（`%LOCALAPPDATA%\VOCROZ`）で動く `pa-engine` のセッションだけで、`--data-dir` を変えた検証用のインスタンスは見ない。
- 取り消すと、WixStdBA は利用者の中止を失敗として扱うので、「アンインストールに失敗しました」の画面になる。何も削除していないことは、インストール先が残っていることとログで確かめる。
