# 0046. 映像の方式（別プロセス、キャプチャ、GPU 合成、エンコードとコンテナ、A/V 同期、外部出力、Production Editor）

- 状態: 採用（2026-12-05）。コーデック、コンテナ、外部出力のライブラリは PO の承認待ち（「PO の承認待ちの点」の節）

## コンテキスト

Beta6 では、静止画、ウィンドウ、画面をキャプチャしてレイヤーで合成し、シーンを切り替え、映像を外部へ出力し、音声と同期させて録画する。
仕様は次のことを求めている。

- GPU 合成と映像のエンコードを音声スレッドから完全に切り離す。高負荷のときは映像のフレームを捨て、どんな場合も音声の処理を止めない（音声最優先の原則）
- 映像のタイムスタンプを音声セッションのタイムラインに同期させ、外部出力と録画を行う
- 録画中に異常終了しても、ファイルが壊れず再生できる
- 合成とシーンの切り替えは、独立した窓の「Production Editor」で操作する。窓を閉じても音声の処理は続く

Beta6 の製作 WP（V2〜V8、Issue #137〜#143）は並行して進めるので、プロセス、モジュール、ポート、スキーマの置き場所を、この ADR で 1 回で決める（ADR-0009 と同じ進め方）。

判断の前提は次のとおり。

- 低レイテンシが必須要件で、オーディオスレッドは AGENTS.md 第 9 節のリアルタイム制約に従う。
- `pa-engine` は 1 つの UI とだけ名前付きパイプでつながり（ADR-0020）、窓が複数あっても `ChannelGroup` で 1 本に見せる（ADR-0038）。
- コーデックとコンテナと外部出力の方式の特許とライセンスは、V0 の調査（`docs/research/video-codec-licensing.md`、Issue #135）に表がある。多くの点が「要確認」で、最終の承認は PO の作業（WBS の PO1）である。
- CI のランナーには GPU も画面もない。

## 決定

### プロセス配置

- 映像の処理は、新しい実行ファイル **`pa-video`**（`apps/pa-video/`）で行う。キャプチャ、GPU 合成、エンコード、録画ファイルの書き出し、外部出力の送信、プレビューの縮小画像の作成は、すべて `pa-video` の中で行い、`pa-engine` では行わない。
  - `pa-video` の異常終了、ハング、GPU のドライバーの不具合、メモリの使いすぎが、`pa-engine` のプロセスに及ばないようにするため。GPU のドライバーや Media Foundation の MFT（ベンダー製を含む）は、同じプロセスにあるとクラッシュもロックも防げない。
- `pa-video` を起動し、監視し、再起動するのは `pa-engine` のコントロールスレッドの `VideoProcessSupervisor`（`apps/pa-engine/src/`）である。起動の OS の処理は `apps/pa-engine/src/win/win32_video_process_launcher` に置く。
  - 起動するのは、映像のプロセスを必要とする最初のコマンド（プレビューの購読、キャプチャの対象の一覧、録画や外部出力の開始、シーンを番組に出す操作）を受けたとき。以後は `pa-engine` の終了まで動かし続ける。映像を使わない本番で、GPU とメモリを使わないため。
  - `pa-video` は `pa-engine` と同じバージョンのフォルダから起動する（`pa-plugin-scanner` と同じ。ADR-0013 の side-by-side の配置に従う）。
  - `pa-video` はジョブオブジェクト（`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`）に入れる。`pa-engine` が異常終了しても `pa-video` が残らないようにするため。
  - `pa-video` は自分の優先度クラスを `BELOW_NORMAL_PRIORITY_CLASS` にし、D3D11 のデバイスの GPU スレッドの優先度を下げる（`IDXGIDevice::SetGPUThreadPriority` に負の値）。CPU と GPU が足りないときに、MMCSS の Pro Audio で動く `pa-engine` のオーディオスレッド（ADR-0008）と、子機との送受信のスレッドに譲るため。`pa-engine` の優先度は変えない（ADR-0008）。
- 死活監視: `pa-video` は 500 ms ごとに `heartbeat` を送る。`VideoProcessSupervisor` は 3 秒届かなければハングとみなして `TerminateProcess` で終わらせる。
- 再起動: 異常終了とハングのあとは自動で起動し直す。ただし 5 分の間に 3 回を超えたら止め、状態を `FAILED` にして通知（`video_process_failed`）を出す。オペレーターの操作（`restart_video_process`）で再び起動できる。
  - ADR-0008 はエンジンを自動で再起動しないと決めたが、それは音が出たり止まったりを繰り返すのを避けるためである。`pa-video` は音を出さないので、自動の再起動でプレビューとキャプチャを早く戻す。原因が解消しないときに起動を繰り返し続けないよう、回数に上限を置く。
  - 再起動の後、録画と外部出力は止まった状態から始める。自動では再開しない（初期ミュートと同じ考え方。オペレーターが確かめてから出す）。シーンとソースの状態は `pa-engine` が持っているので、起動のたびに `pa-engine` が全体を送り直す。
- 映像の状態の正本は `pa-engine`（`session` と `video` のドメイン）が持つ。`pa-video` は、受け取った状態を描画し、エンコードし、書き出す実行役で、保存すべき状態を持たない。`pa-video` が落ちても状態は失われず、UI は従来どおり `pa-engine` だけとやり取りする（エンジン主権）。
- `remote-pa` の子機モードには映像の機能を置かない。

### プロセス間の経路

`pa-engine` と `pa-video` の間の経路は 2 本にする。

| 経路 | 方式 | 運ぶもの |
| --- | --- | --- |
| 制御 | 名前付きパイプ。ADR-0020 のフレーミング（4 バイトの長さ + JSON）、ACL、所有者の SID の確認をそのまま使う。サーバーは `pa-engine`、クライアントは `pa-video`。名前は `\\.\pipe\vocroz-video-<ユーザーの SID>-<データフォルダのハッシュ>`（`ipc` に `video_pipe_name()` を足す） | シーンとソースの状態、録画と外部出力の開始と停止、キャプチャの対象の一覧、ソースの喪失、統計（落としたフレーム数など）、プレビューの縮小画像、`heartbeat` |
| 録画と外部出力の音声 | 共有メモリ上のロックフリー SPSC リング（`video::AudioFeedRing`）。`pa-engine` がマッピングを作り、ハンドルを継承（`PROC_THREAD_ATTRIBUTE_HANDLE_LIST` でこのハンドルだけ）させて `pa-video` に渡す | 48 kHz、ステレオ、float のサンプルと、ブロックごとのサンプル位置。サンプル位置と QPC の対応 |

- 制御のメッセージのスキーマは `video` の `src/wire/`（`link_message_codec`）で 1 か所に定義し、両方のプロセスで同じコードを使う（AGENTS.md 4.4）。DTO は `include/vocroz/video/link_messages.h` で公開する。JSON には `control-protocol` と同じ nlohmann/json を使い、`video` での使用はこのメッセージだけに限る。プレビューの縮小画像も JPEG の Base64 でこの経路に載せる（`pa-engine` のメッセージの上限 `kMaxMessageBytes` に収まる大きさにする。「Production Editor とプレビュー」の節）。
- 共有メモリのレイアウトと読み書きは `video` の `AudioFeedRing` で 1 か所に定義し、両側で同じコードを使う。マッピングを作る OS の処理は、`pa-engine` と `pa-video` のそれぞれの `src/win/` に置く（どちらも単一のアプリだけが使うアダプター）。

### 録画と外部出力に使う音声の受け渡し

- 送り出す音声は、Master のポストフェーダーかルーティングのバスから選ぶ（SRTP 外部出力の ADR-0040 と同じ選び方）。既定は Master。取り出しはストリームタップ（出力を持たないタップのノード）で行い、タップの前に Master と同じリミッターを置く。
- オーディオスレッドの処理は、タップのノードから `AudioFeedRing` のスロットへの書き込みだけにする。
  - リングは固定長のスロット（1 スロットに 1 ブロック = `kBlockSize` フレームのステレオと、その先頭のサンプル位置）の SPSC リングで、容量は 2 秒分。書き込み位置と読み取り位置は共有メモリ上の `std::atomic<std::uint64_t>`（`is_always_lock_free` を `static_assert` で確かめる）。
  - 空きがなければ（`pa-video` が遅れているか、止まっているか、落ちている）、そのブロックを捨てて捨てた数を数える。オーディオスレッドは待たない。カーネルのイベントの通知もしない（`pa-video` が 5 ms ごとに読みに来る）。
  - 共有メモリのページは、タップをグラフに足す前にコントロールスレッドで書き込んで確定させる。オーディオスレッドでページフォールトの処理を待たないため。
- タップが渡すブロックにはエンジンのサンプル位置を付ける。既存の `audio_core::AudioStreamSink` は変えず、位置付きで受け取るポート（`audio_core::TimedAudioStreamSink`）を `audio-core` に足し、`video::AudioFeedWriter` が実装する。
- **エンジンのサンプルクロック**は、`Mixer` が起動からレンダーしたフレーム数の累計（48 kHz、64 ビット）とする。ミキサーに足す（V2）。
- `pa-video` は、スロットのサンプル位置の飛びから欠けた区間を知り、録画と外部出力ではその区間を無音で埋める。時間軸を保つため（ADR-0031 の欠落の扱いと同じ）。

### A/V 同期

- 映像と音声の共通の時間軸は、エンジンのサンプルクロックにする。録画の音声はサンプル位置をそのまま、映像のフレームは時刻をサンプル位置に写してタイムスタンプにする。
- 時刻の対応: オーディオスレッドは、ブロックの処理の始めに「サンプル位置」と「QPC（`QueryPerformanceCounter`）」の組を共有メモリのヘッダーに書く。書き込みはシーケンスロック（書き込みの前後でカウンターを進める）で、読み手を待たない。
  - QPC の読み取りはオーディオスレッドから呼べる時刻のポートで行う（V2 で `VOCROZ_NONBLOCKING` を付けて足す）。
- `pa-video` は、直近 2 秒分の組から、QPC からサンプル位置への 1 次の写像（傾きと切片）を最小二乗で求める。オーディオデバイスの水晶と QPC のずれ（ドリフト）を傾きで吸収するため。写像は `video` の純粋関数（`SampleClockMapper`）で、Linux の CI で単体テストする。
- 映像のフレームのタイムスタンプは、合成した時刻（合成スレッドの周期の QPC）を写像したサンプル位置にする。キャプチャしたフレーム自体の時刻（Windows Graphics Capture の `SystemRelativeTime`）は、ソースの喪失と古さの判定にだけ使う。
- 録画のコンテナの時間の単位（timescale）は、映像も音声も 48000 にする。サンプル位置をそのまま、丸めずに書ける。外部出力の MPEG-TS の 90 kHz へは 15/8 倍で正確に換算できる。
- 許容値: V9 の計測ツール（`docs/testing/av-sync.md`）で、10 分の録画の映像と音声のずれが、中央値で ±20 ms 以内、絶対値の 95 パーセンタイルで 40 ms 以内、録画の最初の 1 分と最後の 1 分の中央値の差が 1 フレーム以内であること。60 fps の 1 フレーム（16.7 ms）の量子化を含めた値で、放送の目安（EBU R37: 音声の先行 40 ms、遅れ 60 ms）の内側に収める。

### キャプチャ

- ウィンドウと画面は Windows Graphics Capture（`Windows.Graphics.Capture`）で取り込む。`IGraphicsCaptureItemInterop` の `CreateForWindow` と `CreateForMonitor` で対象を作り、`Direct3D11CaptureFramePool::CreateFreeThreaded`（バッファ 2 枚）で受け取る。API の呼び出しには Windows SDK に含まれる C++/WinRT を使い、ライブラリは足さない。
  - 対応する OS は Windows 10 1903 以降（Windows Graphics Capture の要件）。それより古い OS では、映像のソースのうちウィンドウと画面を使えない（`UNSUPPORTED`）。
  - ソースごとに最新のフレームを 1 枚だけ持つ（メールボックス）。合成が遅れても古いフレームを溜めない。
  - Windows 11 では黄色い枠を消す（`IsBorderRequired = false`）。マウスカーソルを含めるかはソースの設定にする。
- 静止画は WIC（Windows Imaging Component）で読み込み、1 回だけテクスチャにする。形式は PNG、JPEG、BMP、GIF（最初のフレーム）、辺の長さは 8192 px まで。ファイルはメディアフォルダの中の一覧から選ぶ（ADR-0043 と同じ理由。任意のパスを UI から受け取らない）。
- 取り込める対象の一覧（`CaptureTargetCatalog`）: ウィンドウは表示中で、クローク（非表示の仮想デスクトップなど）でなく、タイトルがあり、VOCROZ 自身の窓でないもの。画面はモニターのデバイス名と解像度。
- 対象の識別と復元: ウィンドウは実行ファイル名とタイトルで、画面はデバイス名で保存する。起動し直したときに見つからなければ、そのソースを `LOST` にする。
- 対象が失われたら（ウィンドウが閉じた、モニターが外れた）、アダプターは `FrameSourceListener` で知らせるだけにする。ドメインはそのソースを `LOST` にし、そのレイヤーは何も描かない（透明）。通知（`video_source_lost`）を出す。ほかのウィンドウへ暗黙に切り替えない（AGENTS.md 1.2 のフェイルセーフ。ADR-0040 の送り出すバスと同じ扱い）。

### GPU 合成

- 合成は Direct3D 11 で行う。合成の画素形式は BGRA8、エンコーダーに渡す前に D3D11 のビデオプロセッサー（`ID3D11VideoProcessor`）で NV12（BT.709、リミテッドレンジ）に変換する。
- アダプターは DXGI の高性能の優先（`IDXGIFactory6::EnumAdapterByGpuPreference`）で選ぶ。キャプチャしたフレームが別のアダプターにあれば、そのフレームを共有テクスチャで写す。
- テストはソフトウェア描画の WARP（`D3D_DRIVER_TYPE_WARP`）で動かす。D3D11 のデバイスはファクトリー関数の引数でハードウェアか WARP かを選べるようにし、合成の結果を画素で確かめるテストを Windows の CI で動かす。
- デバイスが失われたら（`DXGI_ERROR_DEVICE_REMOVED` など）、`pa-video` の中で合成とエンコードの部品を作り直す。録画中ならその録画を止めて閉じ（そこまでは再生できる）、通知（`video_recording_failed`）を出す。
- 合成の大きさとフレームレートは設定にする。既定は 1920×1080、30 fps。1280×720 と、60 fps を選べる。

### フレームを捨てる規則

規則は `video` の純粋関数（`FrameDropPolicy`）にし、Linux の CI で単体テストする。どれも、待つ代わりに捨てる。

| 場所 | 規則 |
| --- | --- |
| キャプチャ | ソースごとに最新の 1 枚だけを持つ。新しいフレームが来たら古いフレームを捨てる |
| 合成の周期 | 合成スレッドは出力のフレームの間隔で動く。1 周期より遅れて起きたら、遅れた分の周期を飛ばし、飛ばした数を数える |
| エンコーダーの入力 | 待ち行列は 2 フレーム。いっぱいなら合成したフレームを捨てて数える。コンテナでは直前のフレームの長さを延ばす |
| 録画の書き出し | 待ち行列が 4 秒分を超えたら、ディスクが追いつかないとみなして録画を止め、通知（`video_recording_failed`、理由は `WRITE_STALLED`）を出す。そこまでのファイルは再生できる |
| 外部出力の送信 | 送信のバッファがいっぱいなら、次の IDR フレームまでのフレームを捨てて数える（途中のフレームだけを送っても復号できないため） |
| プレビュー | 最新の 1 枚だけを持つ |
| 録画と外部出力の音声（`pa-engine` 側） | 上の「音声の受け渡し」のとおり、リングに空きがなければ捨てる |

落としたフレーム数は観測値として `video` の状態に載せ、1 秒ごとに更新する（revision は進めない。ADR-0015 の観測値の規則）。

### エンコーダー

- 映像は H.264 を、OS に付属する Media Foundation のエンコーダー MFT で圧縮する。エンコーダーは VOCROZ に同梱しない。
  - `MFTEnumEx` でハードウェアの MFT（GPU のベンダーのもの）を先に探し、なければ Microsoft のソフトウェアの H.264 エンコーダーを使う。ソフトウェアのときは、既定を 1280×720、30 fps に下げて CPU の負荷を抑える。
  - 設定は低遅延モード（`CODECAPI_AVLowLatencyMode`）、B フレームなし、IDR の間隔は 1 秒、ビットレートは固定（1080p30 で 8 Mbps、1080p60 で 12 Mbps、720p30 で 4 Mbps を既定にする）。B フレームを使わないのは、遅延が増え、表示と復号の順序が変わって A/V 同期と外部出力の扱いが複雑になるため。
  - H.264 の MFT が見つからないとき（Windows の N エディションで Media Feature Pack がないときなど）は、録画と外部出力の開始を `ENCODER_UNAVAILABLE` で失敗させる。合成とプレビューは使える。別のエンコーダーを同梱して自動で切り替えることはしない。
- 音声は AAC-LC（48 kHz、ステレオ、256 kbps）を、OS に付属する Media Foundation の AAC エンコーダー MFT で圧縮する。後で編集し直すための素材は、ADR-0043 の録音（WAV、FLAC のマルチトラック）で同時に残せる。
- エンコーダーは 1 つを録画と外部出力で共有する。GPU のエンコーダーは同時に開けるセッションの数に上限がある製品が多く、負荷も倍になるため。ビットレートは録画と外部出力で同じになる。

### コンテナと異常終了からの復旧

- 録画のコンテナは **fragmented MP4**（ISO BMFF。`ftyp` と、サンプルを持たない `moov`（`mvex` つき）の後に、`moof` と `mdat` の組を続ける）にする。
  - フラグメントの長さは 1 秒で、どのフラグメントも IDR フレームから始める。各フラグメントを書き終えたら、そこまでの部分だけで再生できるファイルになる。プロセスの異常終了で失うのは、書きかけの最後の 1 秒だけである。
  - 書き出しは `WriteFile` で OS に渡すまでにし、フラグメントごとの `FlushFileBuffers` はしない。要件はプロセスの異常終了で、OS のキャッシュに渡ったデータはプロセスが落ちても書かれる。停電への備えのために毎秒ディスクを同期させると、書き出しの遅れが増えるため。
  - 正常に止めたときは、最後に `mfra`（ランダムアクセスの索引）を書いて閉じる。
- fragmented MP4 の書き出し（ボックスの組み立て）は、ライブラリを使わず `video` の `src/wire/`（`fmp4_writer`）に自前で書く。外部の入力を読まない、決まったバイト列の組み立てで、Linux の CI で単体テストでき、V9 の計測ツールとテストで読み戻せる。Bento4（GPL-2.0-or-later と商用の選択制）と libmatroska（LGPL-2.1）は、V0 の調査でライセンスの組み合わせが「要確認」で、使わずに済む。Media Foundation の MPEG-4 File Sink は、フラグメントの切り方と書き出しの失敗を細かく制御できないので使わない。
- 録画中の目印: 録画を始めたら、録画ファイルの隣に `<ファイル名>.partial` を作り、正常に閉じたら消す。
- 次の起動時の復旧: `pa-engine` は起動時にメディアフォルダの中の `.partial` を探し、見つけたら `pa-video` に復旧を依頼する。`pa-video` はファイルを先頭から読み、最後の完全なフラグメントの後ろを切り詰め、`.partial` を消す。結果は通知（`video_recording_recovered`）で示す。切り詰めは `video` の純粋関数（ボックスの境界を探す）で、壊れたファイルを入力にした単体テストを Linux の CI で動かす。復旧の読み取りは外部の入力のパースなので、ボックスの長さと入れ子を検証する（AGENTS.md 6.3）。
- ファイルの置き場所と名前は、ADR-0043 の録音にそろえる。メディアフォルダの下に開始ごとのテイクのフォルダ（`YYYYMMDD-HHMMSS`、重なれば `-2`、`-3`）を作り、`01-Program.mp4` に書く。録画は entity `video_recorder`（`STOPPED`、`RECORDING`）で表し、ADR-0043 の録音（`recorder`）とは別に開始と停止をする。起動時は `STOPPED`。
- 空き容量の下限（`kMinFreeDiskBytes`）と確かめ方は ADR-0043 と同じ値と規則にする。下回ったら録画を止め、ファイルを閉じ、通知を出す。音声は止めない。

### 外部出力

- 映像の外部出力は **SRT**（caller モード）で、H.264 と AAC を **MPEG-TS** に入れて送る。SRT は放送機器と配信ソフト（OBS、vMix など）が受けられる、映像の伝送で広く使われている方式で、パケットの損失を再送で補い、遅延の上限（latency）を設定できる。
  - caller モードにするのは、受信側が待ち受け、VOCROZ が送る側から接続するので、VOCROZ の PC で受信の待ち受けもファイアウォールの規則の追加も要らないため（ADR-0008）。listener モードは要望が出てから足す。
  - SRT の latency の既定は 120 ms（libsrt の既定）で、設定で変えられる。
- 暗号化を必須にする。SRT の AES 暗号化（passphrase、10〜79 文字。鍵長は 128 ビットを既定にし、256 ビットを選べる）を設定しなければ送信の部品を組み立てられない形にし、平文の送信の経路を持たない（ADR-0040 と同じ考え方）。
  - passphrase は秘密情報として扱う。ログに出さず、`control-protocol` のスナップショットとイベントには「設定済みかどうか」だけを載せる。保存は `persistence` の DPAPI で保護する。設定は止めている間だけ変えられる。
- ライブラリは libsrt（Haivision、MPL-2.0）を使い、暗号のバックエンドは Mbed TLS（Apache-2.0）にする。MPL-2.0 は Secondary License（GPL 系）との組み合わせを認めており、Apache-2.0 は GPLv3 系と組み合わせられる。取得とバージョンの固定は V8 で `cmake/libsrt.cmake` と `cmake/mbedtls.cmake` に書き、Windows のビルドでだけ取得する（miniupnpc と同じ）。使ってよい範囲は `video-io` だけにする。
- MPEG-TS の多重化（PAT、PMT、PES、PCR）は、`video` の `src/wire/`（`mpegts_muxer`）に自前で書く。fragmented MP4 と同じく、決まったバイト列の組み立てで、Linux の CI で単体テストできるため。
- 外部出力は entity `video_output` で表し、起動時と再起動時は停止の状態から始める。設定（宛先、ポート、latency、鍵長、stream ID）は保存して戻すが、送信の開始はオペレーターの操作でだけ行う。接続テストは止めている間だけ行い、SRT の接続の確立までを確かめる。
- 採らなかった方式:
  - RTP / SRTP（libsrtp は ADR-0040 で採用済み）: 映像の SDES の SRTP を受けられる配信ソフトと放送機器が少ない。
  - RTMP: 平文か TLS（RTMPS）で、TLS のためにライブラリがさらに要る。配信サービスへは、SRT を受けた配信ソフトから送る運用にする。
  - NDI: SDK の許諾が AGPL での再配布を示していない（V0 の調査）。

### Production Editor とプレビュー

- Production Editor は、ルーティングとメディアの窓と同じく、`webui::WebUiHost` をもう 1 つ作って別の窓で開く（ADR-0038 の方式をそのまま使う）。初期化データの `screen` は `production`、request_id の接頭辞は `pv`、窓を開く求めは `vocroz.window` の `open_production`。値は `apps/pa-desktop/src/app_constants.h` に足す。
- 窓は `pa-engine` への 1 本のパイプを `ChannelGroup` で共有する。Production Editor の窓が操作する entity は映像のもの（`video`、`video_scene`、`video_source`、`video_recorder`、`video_output`）だけで、ほかの窓と重ならない（ADR-0038 の前提を保つ）。
- 窓を閉じても、映像の処理（合成、録画、外部出力）と音声の処理は続く。ミキサーのツールバーの「映像」のボタン（これまで「開発中」の表示）で開く。ブラウザでの開発時は同じ窓で画面を切り替える。
- プレビューは、`pa-video` が合成の結果を縮小して JPEG（WIC のエンコーダー）にし、`pa-engine` を通して UI に送る。
  - 大きさは 480×270、最大 10 fps。JPEG の大きさが `kMaxPreviewJpegBytes`（40 KiB）を超えたら画質を下げて作り直す。Base64 にしてもイベントが `kMaxMessageBytes`（64 KiB）に収まるようにするため。
  - プレビューは UI が購読しているときだけ作る（`set_video_preview`）。Production Editor の窓が開いたら購読し、閉じたら外す。
    - 購読はエンジンの状態で、UI の再接続では外れない。ページは窓を閉じるときに購読を外すが、窓の閉じるボタンやページのハングではページの処理が走らないことがある。そこで `remote-pa`（親機モード）の `PreviewSubscriptionGuard`（`apps/pa-desktop/src/preview_subscription_guard`）が、エンジン側のチャンネルを包んで `video_updated` の revision を覚え、Production Editor の窓を閉じたときに自分で `set_video_preview`（`enabled: false`）を 1 回送る。エンジンにつなぎ直したときに窓が開いていなければ、前の接続で残った購読も同じく外す。request_id の接頭辞は `pvg`（起動ごとの乱数と接続ごとの番号を足す）で、どの窓の応答とも重ならない。
  - `pa-engine` は最新の 1 枚だけを持ち、UI への送信が詰まっていれば古いものを捨てる。イベント（`video_preview`）は `ChannelGroup` ですべての窓に届くが、Production Editor の窓以外は無視する。
  - UI は Canvas に描く（`createImageBitmap`）。DOM を毎フレーム書き換えない（AGENTS.md 第 12 節）。
  - プレビューを WebView に直接映す方法（`pa-video` の窓を埋め込む、共有テクスチャを WebView2 に渡す）は採らない。プロセスをまたいだ窓の埋め込みは、片方のハングがもう片方の窓に及ぶため。プレビューは確認用で、番組の映像の画質と遅延は録画と外部出力で決まる。

### シーンとソースの状態、コマンド

- 状態の値型と規則は `video` のドメインに置き、コマンドの適用、revision、保存は `session` が行う（`session` は `video` に依存する）。`session` が `video` の規則を呼び、`pa-video` には `session` のポート `VideoProcessControl` を通して伝える。`pa-engine` の `VideoProcessSupervisor` がポートを実装する。
- entity: 映像全体の設定とプロセスの状態（`video`。状態は `STOPPED`、`STARTING`、`RUNNING`、`FAILED`）、ソース（`video_source`。UI が振る `src-` で始まる ID）、シーン（`video_scene`。`scene-` で始まる ID。レイヤーはシーンの中に `layer-` で始まる ID で持つ）、番組のシーン、録画（`video_recorder`）、外部出力（`video_output`）。ID の振り方は ADR-0026 のルーティングと同じ。
- 番組に出ているシーン（プログラム）の切り替え（`set_program_scene`）が、ルーティングの適用にあたる。Production Editor では番組に出ていないシーンを編集でき、切り替えで一度に番組へ出す（スタジオモード）。番組に出ているシーンの編集は、そのまま番組に出る。
  - 番組のシーンは起動時に保存したものを戻す。保存がなければ黒い画面のシーンにする。
- 離散の操作（ソースとレイヤーの追加と削除、Z-order、シーンの切り替え）は revision を進め、UI は ACK を待って表示する。レイヤーの位置、大きさ、クロップ、不透明度のドラッグは `set_gain` と同じく seq で後勝ちにし、revision を進めない（ADR-0026 のレベルの扱いと同じ。ドラッグで REVISION_CONFLICT を起こさないため）。
- シーン、ソース、レイヤー、映像の設定は、`session` の設定の永続化のポートで保存する（ADR-0033 と同じ）。
- 映像のプロセスが自動の再起動の上限を超えて `FAILED` になったら、Production Editor の「映像の処理を起動し直す」で `restart_video_process`（entity は `video`）を送り、`VideoProcessControl::restart` で起動し直す。プロセスの状態は観測値なので revision を進めない。
- 取り込む対象（ウィンドウ、画面、静止画のファイル）の一覧を返すコマンドはまだないので、V6 の画面では対象を識別子（実行ファイル名とタイトル、画面のデバイス名、メディアフォルダからのパス）で入力する。一覧から選ぶ操作は「開発中」のトースト通知だけを出す。

### 新しいモジュールと実行ファイル

| 名前 | 種類 | レイヤー | 責務 | 依存してよいモジュール |
| --- | --- | --- | --- | --- |
| `video` | モジュール | ドメイン | ソース、レイヤー、シーンの値型と編集の規則、合成の幾何計算（位置、大きさ、クロップ、不透明度、Z-order）、ソースの喪失の扱い、サンプルクロックへの写像（`SampleClockMapper`）、フレームを捨てる規則（`FrameDropPolicy`）、`pa-video` の中でのパイプラインの組み立て（`VideoPipeline`）、録画と外部出力の音声のリング（`AudioFeedRing`）、`pa-engine` と `pa-video` の間のメッセージ（`src/wire/link_message_codec`）、fragmented MP4 の書き出しと復旧の切り詰め（`src/wire/fmp4_writer`）、MPEG-TS の多重化（`src/wire/mpegts_muxer`）。ポートを定義する | `audio-core`、`common` |
| `video-io` | モジュール | アダプター | Windows Graphics Capture によるウィンドウと画面のキャプチャ、WIC による静止画の読み込みとプレビューの JPEG、Direct3D 11 による合成と NV12 への変換、Media Foundation による H.264 と AAC のエンコード、libsrt による SRT の送信、録画ファイルの書き出し。`video` のポートを実装する | `video`、`common` |
| `pa-video` | 実行ファイル（`apps/pa-video/`） | コンポジションルート | `video-io` のアダプターと `video` のドメインを組み立て、`pa-engine` とのパイプにつなぐ | すべてのモジュール |

- `video` は `audio-core` に、オーディオスレッドから呼べる関数の印（`VOCROZ_NONBLOCKING`）と `TimedAudioStreamSink` のポートのためだけに依存する。
- キャプチャ、合成、エンコードを 1 つのアダプターのモジュールにまとめるのは、どれも同じ D3D11 のデバイスとテクスチャを共有するためである。分けると、テクスチャを渡すための型をドメインのポートに出すか、アダプター同士を依存させる必要があり、どちらも AGENTS.md 4.1 に反する。ドメインのポートでは、フレームを不透明なハンドル（`video::FrameRef`）で表す。
- `video-io` は Windows のビルドでだけ作る（`device` の WASAPI の部分と同じ）。ドメインの `video` は Linux の CI でビルドしてテストする。
- `session` は `video` に依存してよい（`session` → `video` → `audio-core`、`common`。循環しない）。

`video` が定義する主なポート（`include/vocroz/video/ports/`）:

| ポート | 役割 | 実装 |
| --- | --- | --- |
| `CaptureTargetCatalog` | 取り込める対象（ウィンドウ、画面）の一覧 | `video-io` の `WgcCaptureTargetCatalog` |
| `FrameSource` | 1 つのソースの最新のフレーム（`FrameRef`）を渡す | `video-io` の `WgcFrameSource`、`WicStillImageSource` |
| `FrameSourceListener` | ソースの喪失の通知（アダプターからドメインへ） | `video` の `VideoPipeline` |
| `Compositor` | レイヤーの一覧から 1 枚のフレームを合成する | `video-io` の `D3d11Compositor` |
| `VideoEncoder` | 合成したフレームを H.264 にする | `video-io` の `MfH264Encoder` |
| `AudioEncoder` | 音声を AAC にする | `video-io` の `MfAacEncoder` |
| `RecordingFile` | 録画のバイト列を書き出し、閉じる、切り詰める | `video-io` の `Win32RecordingFile` |
| `StreamPublisher` | MPEG-TS のバイト列を送る | `video-io` の `SrtStreamPublisher` |
| `PreviewEncoder` | 合成したフレームを縮小して JPEG にする | `video-io` の `WicPreviewEncoder` |
| `VideoLinkListener` | `pa-video` からのメッセージ（喪失、統計、プレビュー、復旧の結果）を受け取る | `pa-engine` の `VideoProcessSupervisor` が `session` に中継する |

`session` には、`pa-video` へ状態を送り、起動を求めるポート `VideoProcessControl` を足す。

### スレッド

`pa-engine` にスレッドは増えない。`VideoProcessSupervisor` とプレビューの中継はコントロールスレッドで、パイプの送受信は `ipc` の既存のスレッドで行う。オーディオスレッドの仕事は、タップから共有メモリのリングへの書き込みと、サンプル位置と QPC の組の書き込みだけが増える。

`pa-video` のスレッド:

| スレッド | 責務 | 許可する処理 |
| --- | --- | --- |
| コントロールスレッド | パイプの受信、状態の反映、パイプラインの組み立てと作り直し、`heartbeat` | 制約なし |
| 合成スレッド | 出力のフレームの間隔ごとに、各ソースの最新のフレームを合成し、NV12 に変換してエンコーダーの待ち行列へ、縮小してプレビューへ渡す | D3D11 の呼び出し。ほかのスレッドを待たない（待ち行列がいっぱいなら捨てる） |
| エンコードスレッド | 映像と音声のエンコード（音声はリングを 5 ms ごとに読む）。出力を録画と外部出力の待ち行列へ渡す | Media Foundation の呼び出し |
| 録画の書き出しスレッド | fragmented MP4 の組み立てとファイルへの書き出し | ブロッキングのファイル I/O |
| 外部出力の送信スレッド | MPEG-TS の多重化と SRT の送信 | ブロッキングのソケット I/O |

Windows Graphics Capture のフレームの到着は OS のスレッドプールで受け、最新のフレームの差し替えだけを行う。
録画の書き出しと外部出力の送信を別のスレッドにするのは、ディスクの遅れで外部出力を、ネットワークの遅れで録画を止めないため。

### プロセス境界とスキーマの置き場所（AGENTS.md 4.4 に足す）

| 境界 | スキーマの定義 | 対になる定義 |
| --- | --- | --- |
| `pa-engine` と `pa-video`（名前付きパイプの JSON） | `video/src/wire/link_message_codec`（DTO は `include/vocroz/video/link_messages.h`） | なし（両側で同じコードを使う） |
| `pa-engine` と `pa-video`（録画と外部出力の音声の共有メモリ） | `video` の `AudioFeedRing` | なし（両側で同じコードを使う） |
| 録画ファイル（fragmented MP4） | `video/src/wire/fmp4_writer` | 再生ソフト（ISO/IEC 14496-12） |
| 映像の外部出力（SRT 上の MPEG-TS） | `video/src/wire/mpegts_muxer` | 受信機側の実装（ISO/IEC 13818-1） |

UI と `pa-engine` の間の映像のコマンドとイベントは、既存の `control-protocol` に足す（`ui/src/ipc/` も同じ PR で変える）。

### 後続の WP ごとの置き場所

| WP | 作るもの | 置き場所 | 主なクラスとポート | スレッド |
| --- | --- | --- | --- | --- |
| V2 #137 プロセスの骨組み | `pa-video` のエントリポイントとコンポジションルート、起動と監視と再起動、制御のパイプ、音声のリング、インストーラー | `apps/pa-video/src/`（`main.cpp`、`launch_options`、`composition_root`、`src/win/` の共有メモリ）、`apps/pa-engine/src/video_process_supervisor`、`apps/pa-engine/src/win/win32_video_process_launcher`、`modules/ipc`（`video_pipe_name()`）、`modules/video`（`AudioFeedRing`、`AudioFeedWriter`、`link_messages.h`、`src/wire/link_message_codec`）、`modules/audio-core`（`TimedAudioStreamSink`、サンプルクロック）、`modules/session`（`VideoProcessControl`）、`installer/` | `VideoProcessSupervisor`、`AudioFeedRing`、`AudioFeedWriter`、`AudioFeedReader`、`VideoProcessControl`、`VideoLinkListener` | `pa-engine` のコントロールスレッド、オーディオスレッド（リングへの書き込みだけ）、`pa-video` のコントロールスレッド |
| V3 #138 ドメイン | ソース、レイヤー、シーンの値型と規則、合成の幾何計算、ソースの喪失、`SampleClockMapper`、`FrameDropPolicy`、コマンドとイベント、保存と復元 | `modules/video`（`include/vocroz/video/`、`src/state/`）、`modules/session`（コマンドの適用と revision）、`modules/control-protocol`、`ui/src/ipc/` | `VideoScene`、`VideoLayer`、`VideoSource`、`LayerGeometry`、`SampleClockMapper`、`FrameDropPolicy`、`FrameRef` | `pa-engine` のコントロールスレッド（状態）、`pa-video` の合成スレッド（写像と捨てる規則） |
| V4 #139 キャプチャ | ウィンドウと画面のキャプチャ、静止画、対象の一覧、喪失の検知 | `modules/video-io/src/win/`（`wgc_frame_source`、`wgc_capture_target_catalog`、`wic_still_image_source`）、`modules/video-io/include/vocroz/video_io/factories.h` | `FrameSource`、`CaptureTargetCatalog`、`FrameSourceListener` の実装 | OS のスレッドプール（到着）、`pa-video` のコントロールスレッド（一覧） |
| V5 #140 GPU 合成 | D3D11 の合成、NV12 への変換、シーンの切り替え、合成の周期と捨てる処理、プレビューの JPEG | `modules/video-io/src/win/`（`d3d11_compositor`、`wic_preview_encoder`）、`modules/video`（`VideoPipeline`） | `Compositor`、`PreviewEncoder`、`VideoPipeline` | `pa-video` の合成スレッド |
| V6 #141 Production Editor | 別の窓、ソースとレイヤーとシーンの操作、プレビューの描画、「開発中」の解除 | `ui/src/screens/production/`、`ui/src/i18n/`、`apps/pa-desktop/src/`（`open_production`、接頭辞 `pv`）、`modules/webui`（変更があれば） | 画面の Container と、レイヤーの配置の Presentational Component | UI |
| V7 #142 録画と復旧 | H.264 と AAC のエンコード、fragmented MP4、`.partial` と起動時の復旧、空き容量、テイクのフォルダ | `modules/video-io/src/win/`（`mf_h264_encoder`、`mf_aac_encoder`、`win32_recording_file`）、`modules/video/src/wire/fmp4_writer`、`modules/session`（`video_recorder`）、`tests/tools/av-sync`（fragmented MP4 の読み取り） | `VideoEncoder`、`AudioEncoder`、`RecordingFile`、`Fmp4Writer`、`truncate_to_last_fragment()` | `pa-video` のエンコードスレッド、録画の書き出しスレッド |
| V8 #143 外部出力 | SRT の送信、MPEG-TS、passphrase の保存、接続テスト | `cmake/libsrt.cmake`、`cmake/mbedtls.cmake`、`modules/video-io/src/win/srt_stream_publisher`、`modules/video/src/wire/mpegts_muxer`、`modules/session`（`video_output`）、`modules/persistence`（DPAPI） | `StreamPublisher`、`MpegTsMuxer` | `pa-video` の外部出力の送信スレッド |

V9（#144）は、V7 の fragmented MP4 から映像と音声を取り出して測れるようにする。H.264 の復号は計測する PC の外部のツール（ffmpeg など）で Y4M と WAV に変換してから測る手順を `docs/testing/av-sync.md` に足す（復号の部品を製品と試験ツールに持たない）。
V10（#145）の手順書は、この ADR の許容値と、強制終了、ハング、高負荷、デバイスの喪失の確かめ方を使う。

### PO の承認待ちの点

次の点は V0 の調査で「要確認」が残っており、最終の承認は PO の作業（WBS の PO1）である。実装はこの ADR の推奨案で進め、承認の結果で変える場合は、ポートの向こうのアダプターの差し替えで済むようにしてある（エンコーダーは `VideoEncoder`、送信は `StreamPublisher`）。

| 点 | 推奨案 | 承認されなかったときの代わり |
| --- | --- | --- |
| 映像のコーデック | H.264 を OS 付属の Media Foundation の MFT で圧縮し、同梱しない。OS の提供者と GPU のベンダーの契約がアプリの配布者をカバーするかは要確認 | AV1 を Media Foundation の MFT（ハードウェア）で。ハードウェアがない PC では録画と外部出力を使えない |
| 音声のコーデック | AAC-LC を OS 付属の Media Foundation の MFT で | Opus（libopus は採用済み）を MP4 に入れる。互換性の低い再生ソフトがある |
| コンテナ | fragmented MP4 を自前で書く。コンテナ自体の特許は要確認 | Matroska を自前で書く |
| 外部出力 | SRT（libsrt、MPL-2.0）と Mbed TLS（Apache-2.0）。SRT の仕様の利用条件と MPL の適用範囲は要確認 | RTP / SRTP（libsrtp、採用済み）で H.264（RFC 6184）を送る |

AV1 を推奨案にしないのは、ソフトウェアのエンコードが CPU を大きく使い、音声最優先の原則と両立しにくいためである。AV1 のハードウェアのエンコーダーは新しい GPU にしかない。H.264 のハードウェアのエンコーダーはほぼすべての GPU にあり、CPU をほとんど使わない。受信側（配信ソフト、放送機器）も H.264 をほぼ必ず受けられる。

## 理由

- **音声を止めない**: 映像の処理をすべて別のプロセスに置き、音声の受け渡しをオーディオスレッドからの非ブロッキングの書き込みだけにしたので、`pa-video` が落ちても、ハングしても、GPU が詰まっても、オーディオスレッドに届く経路がない。優先度を下げることで、同じ CPU と GPU を取り合うときも音声の側が勝つ。
- **状態をエンジンに置く**: 状態の正本を `pa-engine` に置けば、`pa-video` の再起動はただ全体を送り直すだけで済み、UI の経路もエンジン主権も変わらない。`pa-video` に状態を持たせると、再起動のたびに状態の食い違いと復元の仕組みが要る。
- **配布者の特許の負担**: コーデックを同梱しないことで、VOCROZ の配布物にエンコーダーの実装が含まれない。H.264 と AAC は再生と受信の互換性が最も高い。
- **異常終了に強いコンテナ**: fragmented MP4 は、書けたフラグメントまでが単独で再生でき、最後の索引を書かなくても読める。通常の MP4 は最後に `moov` を書くまで再生できず、異常終了で全体を失う。
- **テスタビリティ**: 写像、捨てる規則、幾何計算、コンテナと MPEG-TS の組み立て、復旧の切り詰め、制御のメッセージはすべて `video` の純粋なコードなので、GPU も画面もない Linux の CI でテストできる。GPU を使う合成は WARP で Windows の CI でテストする。
- **既存の仕組みの再利用**: パイプ（ADR-0020）、別の窓（ADR-0038）、ファイルの置き場所（ADR-0043）、秘密情報と平文の禁止（ADR-0040）、ステージングと revision（ADR-0026）にそろえ、新しい仕組みを増やさない。

## 結果

- AGENTS.md の 2.1、2.2、2.3、3.2、3.3、4.2、4.4、外部ライブラリの表と、`cmake/DependencyRules.cmake`、`modules/README.md`、`.github/labels.yml`（`area: video`）を更新する。モジュールと実行ファイルのディレクトリは、ファイルを置く PR（V2〜V8）で作る。
- `audio-core` に `TimedAudioStreamSink` とエンジンのサンプルクロックが、`session` に `VideoProcessControl` と映像の entity とコマンドが、`ipc` に `video_pipe_name()` が加わる（V2、V3）。
- libsrt と Mbed TLS を外部ライブラリに加える（V8）。CONTRIBUTING.md の依存ライブラリの一覧と配布物のライセンス表示は V8 で更新する。
- Windows 10 1903 より古い OS では、ウィンドウと画面のキャプチャを使えない。H.264 の MFT がない環境では録画と外部出力を使えない。どちらも理由を UI に示す。
- 受け入れテストに、`pa-video` を強制終了またはハングさせても音声が途切れないこと、高負荷で映像のフレームが落ちても音声の XRUN が増えないこと、録画中に `pa-video` と `pa-engine` を強制終了してもファイルを再生できること、A/V のずれが許容値に収まることを加える（V10 の手順書）。
