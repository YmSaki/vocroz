# 脅威モデル

VOCROZ が守るもの（資産）、想定する攻撃者、信頼境界ごとの攻撃経路と対策をまとめる。
対策は、今のコードのどこで実装しているかを添えて書く。
足りない対策は Issue にして番号を書く。
脆弱性の報告の受け付けは [SECURITY.md](../../SECURITY.md) に書く。

この文書は 2026-12 時点の `main` の実装を確かめて書いた。
信頼境界を増やしたり変えたりする PR（新しいパーサー、新しいプロセス、新しい秘密情報）は、同じ PR でこの文書も直す。
RC1 の前の外部のセキュリティレビュー（#192）は、この文書を入力にする。

## 1. 資産

| 資産 | 置き場所 | 漏れたり改ざんされたりしたときの影響 |
| --- | --- | --- |
| 親機の静的鍵（Noise の X25519） | `<データフォルダ>\secrets` に DPAPI で暗号化して保存（`SecretSlot::kHostStaticKey`） | 親機になりすまして子機の音声を受け取れる |
| 子機の静的鍵 | 同上（`SecretSlot::kClientStaticKey`） | その子機になりすませる（参加には招待か再接続トークンも要る） |
| 接続ごとのセッション鍵 | メモリだけ（`transport` の `SecureChannel`） | その接続の音声と制御の盗聴、改ざん |
| 招待トークン（256 bit）と招待コード（50 bit） | 親機のメモリとランデブーサーバーのメモリ。招待コードは画面と招待 URL のフラグメント | 招待を受けていない者が参加を申請できる（音声は親機の承認まで流れない） |
| 招待の失効用の鍵（256 bit） | 親機のメモリ。サーバーはハッシュだけを持つ | 第三者に招待を失効させられる |
| 再接続トークン（256 bit） | 親機と子機のメモリだけ。設定ファイルやログに書かない | 承認を経ずに既存のストリップへ戻れる |
| 出演者の音声と MIDI | ネットワーク上は暗号化。プロセスの中だけで平文 | 盗聴、合奏の妨害 |
| 本番の出力（親機のミックス） | `pa-engine` | 本番中の音の停止や意図しない音の出力 |
| SRTP 外部出力の鍵、映像の外部出力の SRT の passphrase（計画） | DPAPI で保存。UI には「設定済みかどうか」だけを返す | 外部の放送経路の盗聴、なりすまし |
| 設定、プラグインの一覧と状態、録音ファイル | `<データフォルダ>` と、利用者が選んだ録音先 | 起動時の状態の改ざん、録音の漏えい |
| 更新マニフェストの署名鍵（Ed25519 の秘密鍵。現用と予備） | 現用は CI の Secrets と担当者のオフラインの控え、予備はオフラインの媒体だけ（`tools/release/README.md`）。リポジトリには置かない | 任意の更新を全利用者に配れる |
| コード署名の証明書（Authenticode、未入手） | CI の Secrets（入手後） | なりすました配布物を正規のものに見せられる |
| ランデブーサーバーの TLS の鍵と招待の記録 | サーバーのホスト | 招待の解決の応答を差し替えられる。指紋付きの招待 URL を貼り付けた子機は差し替えに気付いて接続しない（3.4） |
| リポジトリと CI の権限（`CLAUDE_CODE_OAUTH_TOKEN` などの Secrets、`GITHUB_TOKEN`） | GitHub | ソースやリリースの改ざん |

## 2. 攻撃者モデル

| 記号 | 攻撃者 | できること |
| --- | --- | --- |
| A1 | 経路上の攻撃者 | 親機と子機、アプリとランデブーサーバーの間のパケットの盗聴、改ざん、再送、破棄、送信元の偽装 |
| A2 | インターネット上の任意の者 | 親機、子機、ランデブーサーバーへ任意の UDP と HTTP を送る。招待は持たない |
| A3 | 招待を受けた者、元の出演者、改変した子機 | 親機の静的公開鍵を知っている。有効な招待トークンや再接続トークンを持つことがある。プロトコルに従わないメッセージを送る |
| A4 | 悪意のある親機（子機から見て） | 子機へ任意の制御メッセージと返送の音声を送る |
| A5 | ランデブーサーバー（ホスティング、前段の TLS 終端を含む）の乗っ取り | 招待の解決の応答、PUNCH の候補アドレス、STUN の応答を偽る |
| A6 | 同じ PC の別のユーザー | 名前付きパイプ、名前付きミューテックス、共有メモリの名前の先取りや接続を試みる |
| A7 | 配布と更新の経路の攻撃者 | インストーラー、更新マニフェスト、更新パッケージを差し替える |
| A8 | 不良または悪意のあるプラグイン、壊れたメディアファイル | 親機のプロセスの中や、スキャン用のヘルパーの中でコードを実行する。壊れた出力を返す |
| A9 | サプライチェーン | 依存ライブラリ、npm と Go のパッケージ、GitHub Actions に悪意のあるコードを混ぜる |

範囲外とするもの:

- 利用者と同じユーザー権限か管理者権限で動くマルウェア。設定ファイル、DPAPI の秘密情報、プロセスのメモリを読める。OS のアカウントの分離に頼る
- PC への物理的なアクセス
- 招待 URL を利用者自身が公開の場所に貼るなど、運用の誤り。ただし招待は 30 分で失効し、参加には親機の承認が要る

## 3. 信頼境界ごとの攻撃経路と対策

STRIDE の分類（S なりすまし、T 改ざん、R 否認、I 情報漏えい、D サービス妨害、E 権限昇格）で整理する。

### 3.1 子機と親機の間の UDP（独自プロトコル）

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| I、T | A1 が音声と制御を盗聴、改ざんする | すべてのパケットを Noise_IK（`Noise_IK_25519_ChaChaPoly_BLAKE2s`）で確立した鍵の AEAD で保護し、ヘッダーを関連データにする（`transport/src/noise_ik_handshake.cpp`、`secure_channel.cpp`）。平文の経路はない | |
| T | A1 がパケットを再送する（リプレイ） | 復号の前にシーケンス番号の窓で判定して捨てる（`SecureChannel` の `kReplayWindowPackets`。`TransportError::kReplayed`） | |
| S | A2 が親機になりすます | IK パターンなので、子機は親機の静的公開鍵を知らなければ鍵交換を始めず、親機の静的鍵を持たない相手とは鍵交換が成り立たない | |
| S、E | A3 が承認なしに音声を流す、Master や他のチャンネルを操作する | 制御メッセージのデコーダーを向きごとに分け、子機から親機へは参加の申請と自分の状態の通知しか表せない（`session/src/wire/peer_message_codec`）。承認前の接続のメディアは捨てる（`apps/pa-engine/src/peer_receive_path.cpp`）。招待トークンと再接続トークンは定数時間で照合する（`session/src/detail/token_utils.h`）。招待は親機自身も期限と失効を照合する（`session/src/invite_book.cpp`）。子機の MIDI は承認済みの接続のものだけを受け付ける（`session` の `PeerMidiInbox`） | |
| D | A2 が不正なパケットを大量に送る | パケット長の上限（`kMaxPacketBytes`）と、ヘッダーの検証、窓の判定を復号より先に行う。パーサーはファジングしている（`transport/tests/fuzz/packet_fuzz.cpp`、`session/tests/fuzz/peer_message_fuzz.cpp`） | |
| D | A3 が鍵交換だけを済ませ、申請せずにキープアライブを続ける接続を多数張り、接続の枠（64）を埋める | 承認待ちは 16 件まで（`session_constants.h`）。受信が 5 秒途絶えた承認前の接続は閉じる（`HostPeerHandler::on_peer_timeout`）。鍵交換から 10 秒のうちに参加か再接続の申請が届かない接続は閉じ、申請のない接続は 16 まで保って超えたら古いものから閉じる（`session/src/unrequested_peer_book.h`、ADR-0055）。結合テストで、上限を超える数の申請しない接続の中でも正規の子機が参加できることを確かめている（`tests/integration/admission_flood_test.cpp`） | |
| T | A4 が子機に不正な制御メッセージや返送の音声を送る | 子機側のデコーダーは親機から子機への種別だけを受け付ける。返送の音声は Opus のデコーダーを通るだけで、子機の状態は変えない | |
| R | 出演者が操作を否認する | 対象にしない（合奏の用途では操作の否認を問題にしない）。参加と承認はログに残す | |

### 3.2 ランデブーサーバー（HTTPS の招待 API、UDP の STUN とランデブーメッセージ）

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| S | A2 が招待コードを総当たりで引き当てる | 招待コードは 50 bit で 30 分で失効する。解決の API は送信元ごとにレート制限する（`infra/rendezvous/internal/ratelimit`、`internal/httpapi/httpapi.go`）。招待コードは参加を申請する権利しか与えない | |
| I | 招待コードがアクセスログに残る | 招待 URL はコードをフラグメントに入れ、API はコードと鍵を本文で受け取る（ADR-0006、ADR-0012） | |
| D | A2 が招待を上限まで登録する、大きな本文を送る、接続を保持し続ける | 登録と解決のレート制限、本文の上限（`http.MaxBytesReader`）、読み取りの時間制限（`cmd/rendezvous/main.go`）、UDP の REGISTER と STUN のレート制限 | |
| D | サーバーを反射攻撃の踏み台にする | 不正なパケットには応答しない。PUNCH の候補から未指定、マルチキャスト、ポート 0 のアドレスを除く（ADR-0012） | |
| S | 第三者が招待を失効させる | 失効用の鍵はハッシュだけを保持し、定数時間で照合する（`internal/invite/invite.go`） | |
| T | アプリ側で応答を偽られる | アプリはランデブーサーバーの URL に https だけを受け付け（localhost を除く。`network/src/rendezvous_url.cpp`）、リダイレクトに従わず、応答の本文を 16 KiB で打ち切る（`network/src/win/winhttp_https_transport.cpp`）。REGISTERED と PUNCH はサーバーのアドレスから届き、トランザクション ID とランデブー ID が一致するものだけを受け付ける（ADR-0021）。応答のパーサーはファジングしている（`network/tests/fuzz/`、Go の `FuzzParse*`、`FuzzInviteRequests`） | |

### 3.3 NAT 越えと自動ポート開放（PCP、NAT-PMP、UPnP-IGD）

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| T、D | LAN 内の A2 がゲートウェイの応答を偽る | PCP と NAT-PMP は固定長のバイナリを `network/src/wire/` で検証し、ファジングしている（`port_mapping_fuzz.cpp`）。UPnP-IGD は miniupnpc に任せ、二重 NAT の外部アドレスは成功として扱わない。ポート開放はどれも失敗してもエラーにしない | |
| I | ポート開放で親機のポートが外から見える | 開けるのは UDP の 1 ポートだけで、届くパケットは 3.1 の検証を通る。セッションの終了時に削除し、寿命は 1 時間 | |

### 3.4 ランデブーサーバーへの信頼（A5）

ランデブーサーバーはメディアを中継せず、メディアの鍵も持たない。子機は親機の静的公開鍵と招待トークンを解決の応答から受け取るので、乗っ取られたサーバーは公開鍵を差し替えて親機になりすまそうとできる。

- 今ある対策: 招待 URL のフラグメント（サーバーに送られない）に、招待コードと並べて親機の公開鍵の指紋（BLAKE2b の 125 bit）を入れる。子機は解決の応答の公開鍵の指紋を照合し、一致しなければ鍵交換を始めずに `HOST_KEY_MISMATCH` で止まる。指紋のない招待（招待コードだけ、旧形式の URL）は `INVITE_UNVERIFIABLE` で受け付けない（`session/include/vocroz/session/invite_code.h`、`session/src/client_session.cpp`、ADR-0054）
- 残る危険（受け入れる）: `/join` のページはランデブーサーバーが配信するので、ホスティングが乗っ取られるとページのスクリプトを書き換え、`vocroz://` のリンクの指紋を差し替えられる。招待 URL をアプリへ直接貼り付ける経路はこの影響を受けない（ADR-0054）

サーバーが止まっても、確立済みのセッションは続く（ADR-0012）。

### 3.5 UI とエンジンの名前付きパイプ（`remote-pa` と `pa-engine`）

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| S、E | A6 がパイプに接続してエンジンを操作する | パイプの名前にユーザーの SID を入れ、セキュリティ記述子を `O:<SID>D:P(A;;GA;;;<SID>)` にする（`ipc/src/win/win32_security.cpp`）。`PIPE_REJECT_REMOTE_CLIENTS` でネットワーク越しの接続を拒否する（`ipc/src/win/named_pipe_server.cpp`） | |
| S | A6 が先に同じ名前で待ち受け、UI のコマンドを受け取る | サーバーは `FILE_FLAG_FIRST_PIPE_INSTANCE` で作り、先取りされていれば起動を止める。クライアントは `SECURITY_IDENTIFICATION` で開き、パイプの所有者の SID が自分と一致することを確かめる（`ipc/src/win/named_pipe_client.cpp`） | |
| T、D | 不正なフレームや巨大なメッセージ | 本文の長さが 64 KiB（`kMaxMessageBytes`）を超えたら読まずに切断する（`ipc/src/frame_codec.cpp`、`frame_codec_fuzz.cpp` でファジング）。JSON は `control-protocol` で検証する（`json_codec_fuzz.cpp` でファジング） | |
| D | UI がハングしてエンジンの送信が詰まる | 未送信が 1 MiB（`kMaxQueuedBytes`）を超えたら接続を切る（ADR-0020） | |
| E | 同じユーザーの別のプロセスがパイプに接続する | 範囲外（2 節）。同じユーザーの権限で動くものは、パイプを使わなくてもエンジンを操作できる | |

`remote-pa` の単一インスタンスの引数の受け渡し（ADR-0048）も、同じ `ipc` のパイプ（ACL、所有者の確認、フレーミング）を使い、渡す内容を招待だけに限って検証する（`apps/pa-desktop/src/instance_forwarding.cpp`、`instance_forwarding_fuzz.cpp` でファジング）。

### 3.6 WebView（`webui`）と UI

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| E | WebView に外部のページを読み込ませ、ネイティブ連携（`window.__JUCE__`）からエンジンを操作する | リソースプロバイダーのルート以外への移動を止める（`webui/src/juce/juce_web_ui_host.cpp` の `pageAboutToLoad`）。新しいウィンドウ（`window.open`、`target="_blank"`）は開かない（同じファイルの `newWindowAttemptingToLoad`。JUCE が要求を処理済みにし、`window.open` は `null` を返す）。UI は実行ファイルに埋め込んだ `ui/dist` だけを配信し、`..` を含むパスを拒否する（`webui/src/ui_resource.cpp`） | |
| E | 子機の表示名などに仕込んだスクリプトが UI で実行される（XSS） | Preact がテキストをエスケープして描画し、`innerHTML` や `dangerouslySetInnerHTML` は使っていない。表示名は制御文字と不正な UTF-8 を拒否し、64 バイトまで（`session/src/wire/peer_message_codec`）。Content-Security-Policy でスクリプトとスタイルの読み込み元をリソースプロバイダーのルートに限り、インラインのスクリプト、イベントハンドラー属性、`eval` を禁止する（`ui/vite.config.ts` がビルドの成果物の `index.html` に入れる） | |
| E | 製品のビルドで DevTools を開いて任意のコマンドを送る | 同じユーザーの操作なので権限は越えないが、誤操作や誘導の余地をなくす。製品のビルド（Release）では JUCE が WebView2 の DevTools を無効にするので、F12 でも右クリックでも開けない（Debug のビルドだけ開ける。`webui/src/juce/juce_web_ui_host.cpp` の `UiWebView`、JUCE の更新時の確認は `cmake/juce.cmake`）。WebView の中では入力欄の外の既定のコンテキストメニューを出さない（`ui/src/utils/context-menu.ts`） | |
| I | WebView で生の PCM を扱う | 扱わない（AGENTS.md 1.1）。メーターは統計値だけを送る | |

### 3.7 URL スキーム `vocroz://` と起動引数

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| E | Web ページが細工した `vocroz://` で VOCROZ を起動し、意図しない参加や操作をさせる | ブラウザが起動の前に確認を出す。受け付けるのは `join` と招待コードだけで、ほかは無視する（`session/src/invite_code.cpp`、`invite_fuzz.cpp` でファジング）。起動しても自動では参加せず、出演者が確認して申請するまで何も送らない（ADR-0006） | |
| T | URL スキームの登録を書き換える | 登録はユーザー単位（`HKCU\Software\Classes\vocroz`）。書き換えられるのは同じユーザーの権限だけ（範囲外） | |

### 3.8 更新（`pa-updater`、更新マニフェスト、起動スタブ）

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| T、E | A7 が更新パッケージを差し替える | マニフェストを Ed25519（libsodium）で検証し、パッケージの SHA-256 と大きさを照合する（`update/src/manifest_verifier.cpp`、`wire/manifest_codec.cpp`、`manifest_fuzz.cpp` でファジング）。公開鍵が埋め込まれていなければすべて拒否する。`url` は https だけを受け付ける | |
| T | A7 が古い版へ戻す（ダウングレード） | 現在より新しい版だけを受け付ける（`update/src/update_policy.cpp`） | |
| T、D | A7 が過去の正規のマニフェストを配り続けて更新を止める（freeze） | マニフェストに署名の対象の有効期限（`expires`）を持たせ、期限を過ぎたものでは更新を判断せず「確認できない」と扱う（`update/src/update_checker.cpp`、`wire/manifest_codec.cpp`、ADR-0057）。`tools/release` は既定 30 日、上限 90 日の期限で署名する。止められるのは最後に配ったマニフェストの期限までで、利用者の PC の時計が遅れていればその分だけ長くなる | |
| S | 署名鍵の漏えいや紛失 | 秘密鍵はリポジトリに置かない（`tools/release/`）。`pa-updater` に現用と予備の 2 つの公開鍵を埋め込み、どちらの署名も受け付ける（`update/src/manifest_verifier.cpp` の `parse_trusted_keys`）。1 つを失うか漏らしたら、予備で署名した版で新しい鍵の組へ切り替える。予備はオフラインで保管する（ADR-0065、手順は `tools/release/README.md`）。漏れた鍵は、利用者が切り替えた版へ更新するまで悪用されうる（受け入れたリスク）。両方を失うか漏らしたら再インストールが要る | |
| S | A7 がなりすましたインストーラーや実行ファイルを配る | 展開した `.exe` と `.dll` の Authenticode を検証する実装はある（`apps/updater/src/win/wintrust_code_signature_verifier.cpp`）が、`publisher` が空のあいだは省く（ADR-0013） | 証明書を入れて署名と署名者の確認を有効にする（#193） |
| D | 本番中に更新が走って音が止まる | セッション中は名前付きミューテックスで判定して適用しない（`update/src/session_lock.cpp`）。起動確認に失敗したら戻す | |
| T | 現行版のポインターファイルを書き換える | 書けるのは同じユーザーの権限だけ（範囲外）。形式は `update/src/wire/install_pointer_codec` で検証する（`install_pointer_fuzz.cpp` でファジング） | |

### 3.9 プラグイン（VST3）とスキャン用のヘルパー

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| D | A8 の不良プラグインのスキャンで `pa-engine` が落ちる、止まる | スキャンはファイルごとに別のプロセス（`pa-plugin-scanner`）で行い、時間を区切る（`plugin-host/src/juce/juce_helper_plugin_scanner.cpp`）。ヘルパーの出力は 64 MiB、件数、文字列の長さ、チャンネル数の上限で検証する（`plugin-host/src/scan_messages.cpp`、`plugin_host_constants.h`、`scan_messages_fuzz.cpp` でファジング） | |
| E | A8 の悪意のあるプラグインが `pa-engine` の中で任意のコードを実行する | 受け入れたリスクとする。挿入したプラグインはエンジンのプロセスで動き、利用者の権限を持つ。プラグインは利用者が自分で入れて選ぶものとして扱う | |
| D | プラグインが MIDI の洪水で処理を止める | 1 回の処理に渡す MIDI イベントの上限（`kMaxMidiEventsPerProcess`） | |

### 3.10 SRTP 外部出力

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| I | 平文で誤って送る | 送信の部品（`ExternalStreamSender`）は検証済みの鍵から作る `SrtpProtector` なしには作れず、NULL 暗号のポリシーを使わない。暗号化に失敗したパケットは捨てる（`transport/src/external_stream_sender.cpp`、ADR-0040） | |
| I | 鍵の漏えい | すべて 0 の鍵を拒否する（`transport/src/srtp_master_key.cpp`）。鍵は DPAPI で保存し、UI とログに出さない | |
| I | libsrtp の内蔵の AES が定数時間でない | 送信側だけで使い、相手が処理時間を細かく測れる状況は考えにくいと判断した（ADR-0040） | 外部のレビューでの確認（#192） |

### 3.11 `pa-engine` と `pa-video`（計画中、ADR-0046）

`pa-video` はまだ実装されていない（#137 以降）。ADR-0046 の設計では次の対策をとる。実装の PR でこの節を実装の場所に書き換える。

- 制御のパイプは ADR-0020 と同じ ACL、所有者の確認、フレーミングを使う（`ipc` の `video_pipe_name()`）
- 音声の共有メモリは名前を付けず、`PROC_THREAD_ATTRIBUTE_HANDLE_LIST` でそのハンドルだけを `pa-video` に継承させる
- 録画ファイルの復旧の読み取りはボックスの長さと入れ子を検証する。メッセージのパーサーはファジングしている（`video/tests/fuzz/link_codec_fuzz.cpp`）。MP4 の復旧の読み取りは、作るときにファジングの対象に加える（#142）
- 映像の外部出力（SRT）は passphrase なしには送信の部品を作れない形にし、passphrase は DPAPI で保存する

### 3.12 設定、ログ、秘密情報の保存（`persistence`）

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| I | A6 が秘密情報を読む | 静的鍵、外部出力の鍵などは DPAPI（ユーザー単位、用途ごとのエントロピー）で暗号化して保存する（`persistence/src/win/dpapi_data_protector.cpp`、`secret_file_store.cpp`）。データフォルダは `%LOCALAPPDATA%` の下 | |
| I | ログや診断レポートに秘密情報が載る | 書く側で載せない（AGENTS.md 6.4）。出力の直前にも、長い英数字の並び、招待コード、グローバルな IPv4 アドレス、ユーザー名を伏せる（`persistence/src/secret_masker.cpp`） | |
| T、D | 壊れた設定ファイルで起動できない、ミュートが外れる | 一時ファイルに書いて置き換え、1 世代のバックアップを残す（`persistence/src/atomic_file.cpp`）。設定のパーサーはファジングしている（`settings_fuzz.cpp`）。初期状態はミュート | |

### 3.13 サプライチェーンと CI

| 分類 | 攻撃経路 | 今ある対策 | 欠けている対策 |
| --- | --- | --- | --- |
| T | A9 が依存ライブラリに悪意のあるコードを混ぜる、既知の脆弱性を持つ版を使い続ける | C++ のライブラリは URL とハッシュかコミットで固定する（`cmake/<ライブラリ名>.cmake`、ADR-0010）。Dependabot が GitHub Actions、Go（`infra/rendezvous`、`tools/release`）、npm（`ui/`）を毎月確かめる（`.github/dependabot.yml`）。C++ のライブラリは、`cmake/*.cmake` で固定したコミットを毎月 OSV の記録と照らし、該当があれば Issue を作る（`.github/workflows/cpp-deps-audit.yml`、`.github/scripts/cpp_deps_osv.py`） | |
| T、E | A9 が GitHub Actions のタグを付け替える | すべてのアクションをコミットの SHA で固定し、タグ名をコメントに残す。Dependabot が SHA とコメントをそろえて更新する（`.github/workflows/*.yml`、`.github/dependabot.yml`）。CI の `GITHUB_TOKEN` は `contents: read`（`ci.yml`）。`claude.yml` の `GITHUB_TOKEN` は書き込みの権限を持たず（書き込みは Claude GitHub App のトークンで行う）、権限ごとに理由を書く。各ジョブに `timeout-minutes` を付ける | |
| E | 第三者が `@claude` で CI の費用や権限を使う | オーナーと共同作業者のコメントだけに反応する（`.github/workflows/claude.yml`） | |

## 4. 欠けている対策の一覧

| Issue | 内容 | 境界 |
| --- | --- | --- |
| #192 | RC1 の前の外部のセキュリティレビュー | 全体 |
| #193 | コード署名の証明書と、更新時の署名者の確認 | 3.8 |
