# video-io

`video` のポートを Windows の API で実装する、アダプターレイヤーのモジュールです（[ADR-0046](../../docs/adr/0046-video-architecture.md)）。
キャプチャ、合成、エンコードが同じ Direct3D 11 のデバイスとテクスチャを共有するので、映像の入出力の実装をこのモジュールにまとめます。
Windows でだけビルドします（Linux では `CMakeLists.txt` の先頭で抜けます）。

## 責務

今あるもの（V4、V5）:

- Direct3D 11 のデバイス（`GpuDevice`）。本番は DXGI の高性能の優先で選んだ GPU、テストは WARP（ソフトウェア描画）
- ウィンドウと画面の取り込み（`WgcFrameSource`、Windows Graphics Capture）。`CreateFreeThreaded` のフレームプール（バッファ 2 枚）で、
  到着を OS のスレッドプールで受け、最新の 1 枚だけを持つ。Windows 11 では黄色い枠を出さない。カーソルの有無はソースの設定に従う
- 取り込める対象の一覧（`WgcCaptureTargetCatalog`）。ウィンドウは表示中、クロークでない、タイトルがある、VOCROZ 自身の窓でないもの。
  画面はモニターのデバイス名と解像度
- 静止画（`WicStillImageSource`、WIC）。PNG、JPEG、BMP、GIF（最初のフレーム）、辺は 8192 px まで。
  メディアフォルダからの相対パスだけを受け付け、フォルダの外（絶対パス、`..`、外を指すリンク）は開かない
- 対象の喪失（ウィンドウが閉じた、モニターが外れた）は `FrameSourceListener` で 1 回だけ知らせる。ほかの対象へは切り替えない
  （`GraphicsCaptureItem.Closed` は対象を作ったスレッドにメッセージループがないと届かないことがあるので、
  窓とモニターがまだあるかを 500 ms ごとにスレッドプールでも確かめる）
- Windows 10 1903 より古い OS では、ウィンドウと画面の取り込みと一覧が `kUnsupported` を返す
- 合成（`D3d11Compositor`、V5）。キャンバスの大きさの BGRA8 のテクスチャを不透明の黒で塗り、レイヤーを奥から順に、
  `video` の `plan_composition()` が決めた範囲と不透明度で、乗算済みアルファで重ねる（`D3d11QuadRenderer`、シェーダーは起動時に
  `D3DCompile` でコンパイルする）。描画先は 4 枚まで使い回し、エンコーダーとプレビューがすべて持っていればその周期の合成をやめる。
  シェーダーから読めないフレーム（Windows Graphics Capture）は写してから描く
- NV12 への変換（`D3d11Nv12Converter`、V5）。`ID3D11VideoProcessor` で BGRA8 を BT.709 のリミテッドレンジの NV12 にする。
  録画（V7）と外部出力（V8）のエンコーダーが使う。ビデオの機能のないデバイスでは `kUnsupported`
- プレビューの JPEG（`WicPreviewEncoder`、V5）。合成したフレームを GPU で 480×270 に縮小し、CPU に読み出して WIC で JPEG にする。
  上限（40 KiB）を超えたら画質を下げて作り直す
- 本番のデバイスは `SetGPUThreadPriority` で GPU の優先度を下げる（映像はフレームを捨ててよく、ほかのプロセスに譲るため）

V7 で足したもの:

- H.264 のエンコード（`MfH264Encoder`、Media Foundation）。合成と同じアダプターのハードウェアエンコーダーを先に探し
  （`MFTEnum2` をアダプターの LUID で絞る）、なければ Windows に付属するソフトウェアのエンコーダーを使う。固定のビットレート、
  低遅延、B フレームなし、GOP は 1 秒で、`request_idr()` のフレームを IDR にする。GPU のテクスチャを受け付けるエンコーダーには
  NV12 のテクスチャを DXGI のデバイスマネージャー経由でそのまま渡し、受け付けないエンコーダーには CPU のメモリに写して渡す。
  非同期のエンコーダー（ハードウェア）はイベントを待たずに覗き、入力を受け付けないときはそのフレームを捨てる
- AAC のエンコード（`MfAacEncoder`、Windows に付属する AAC-LC のエンコーダー）。48 kHz、ステレオ。ビットレートは選べる値
  （96、128、160、192 kbps）のうち、求めた値を超えない最も高いものにする。先頭の遅れは 1024 サンプルとして扱う
- 録画のファイル（`Win32RecordingFile`、`Win32RecordingStorage`）。目印（`.partial`）をファイルより先に作り、`WriteFile` で
  OS に渡すまでにして断片ごとには同期しない。書くたびに空きを調べ、64 MiB を下回るなら書かずに `kDiskFull` を返す

V8 で足したもの:

- SRT の送信（`SrtStreamPublisherFactory`、`SrtStreamPublisher`、libsrt。暗号のバックエンドは Mbed TLS）。caller で接続し、
  live のモード、AES（passphrase と鍵長 16 か 32 バイト）、`SRTO_ENFORCEDENCRYPTION` で暗号化しない相手には接続しない。
  名前の解決は `getaddrinfo` で、最初の 2 つのアドレスまで試す。接続は 3 秒で諦め、断られた理由で `kRejected`
  （passphrase の違いなど。ほかのアドレスは試さない）と `kConnectFailed`（届かない）を分ける。接続の後は送信を非ブロッキングにし、
  MPEG-TS を 1316 バイト（188 バイトのパケット 7 つ）ずつ `srt_sendmsg2` で送る。送信のバッファがいっぱいなら `kBufferFull`
  （`video` の `VideoStreamer` が次の IDR まで捨てる）、切れたら `kConnectionFailed` を返す。
  ログには宛先、passphrase、ストリーム ID を出さない

持たない責務: ソースの状態（`LOST`、`UNSUPPORTED`）とフレームを捨てる規則の判断（`video`）、
静止画の一覧の作成とコマンドの適用（`session` と `pa-engine`）。

## 公開 API

| ヘッダー | 内容 | 呼ぶスレッド |
| --- | --- | --- |
| `vocroz/video_io/factories.h` | `make_d3d11_gpu_device()`、`make_wgc_capture_target_catalog()`、`make_wgc_frame_source()`、`make_wic_still_image_source()`、`make_d3d11_compositor()`、`make_wic_preview_encoder()` | COM を MTA で初期化した `pa-video` のコントロールスレッド（作った合成とプレビューの部品は合成スレッドが使う） |
| `vocroz/video_io/factories.h` | `make_mf_h264_encoder()`、`make_mf_aac_encoder()` | COM を MTA で初期化した `pa-video` のエンコードスレッド |
| `vocroz/video_io/factories.h` | `make_win32_recording_storage()` | どこで作ってもよい。使うのは録画の書き出しスレッド |
| `vocroz/video_io/factories.h` | `make_srt_stream_publisher_factory()` | どこで作ってもよい（作るときに `srt_startup()`、壊すときに `srt_cleanup()`）。接続と送信は外部出力の送信スレッド |

具象クラスは公開しません（AGENTS.md 5.1）。フレームの実体（`D3d11FrameHandle`）は `src/win/` にあり、合成とプレビューだけが中身を読みます。
NV12 への変換（`D3d11Nv12Converter`）は `src/win/` の内部の部品で、H.264 のエンコーダーが使います。

## 依存してよいモジュール

`video`、`common`（AGENTS.md 4.2）。Windows SDK の C++/WinRT、Direct3D 11、DXGI、WIC、DWM、Media Foundation と、
外部ライブラリの libsrt（`cmake/libsrt.cmake`、MPL-2.0）と Mbed TLS（`cmake/mbedtls.cmake`、Apache-2.0）を使います。
どちらも Windows のビルドでだけ取得し、型は `src/win/` の外に出しません。

## テスト

`video_io_tests` は Windows の CI で動きます。デバイスは WARP で作るので GPU は要りません。

- 静止画: テストの中で WIC で画像を書き、読み込んだテクスチャの画素（乗算済みアルファ、GIF の最初のフレーム）、
  大きさの上限、フォルダの外のパスと偽った形式を受け付けないことを確かめます
- ウィンドウ: テストの中で 1 色の窓を出して取り込み、中央の画素と、窓を閉じたときの喪失の通知を確かめます
- 画面と一覧: 最初のモニターを取り込めることと、一覧に自分の窓が載らないことを確かめます
- 合成: 1 色のテクスチャを重ね、合成したテクスチャの画素で位置、大きさ、クロップ、不透明度、Z-order、LOST のソースのレイヤーが
  透明になること、描画先の使い回しを確かめます
- NV12: 白、黒、赤を変換し、Y と Cb、Cr が BT.709 のリミテッドレンジの値になることを確かめます（ビデオプロセッサーがなければスキップ）
- プレビュー: 合成したフレームを JPEG にし、WIC で読み戻して大きさと色、上限を確かめます

Windows Graphics Capture を使えない環境（デスクトップのないセッションなど）では、ウィンドウと画面のテストはスキップします。
実機での確認は [docs/testing/beta6-video.md](../../docs/testing/beta6-video.md) にあります。
- H.264: ソフトウェアのエンコーダー（CI に GPU はない）で、最初の出力が SPS と PPS を含む IDR であること、タイムスタンプが渡した値の
  まま出ること、IDR を求めたフレームが IDR になることを確かめます（Media Foundation か NV12 への変換がなければスキップ）
- AAC: 1 秒の正弦波で、1024 サンプルのフレームが隙間なく並び、最初のフレームが先頭の遅れの分だけ前から始まることを確かめます
- 録画のファイル: 一時フォルダで、目印、書き足し、読み戻し、切り詰め、開き直し、上書きの拒否を確かめます
- SRT: テストの中で libsrt の listener をループバックで待ち受け、暗号化した接続で送ったバイト列が 1316 バイトずつ同じ順で届くこと、
  ストリーム ID、AES-256、passphrase の違いと暗号化しない listener での `kRejected`、listener がないときの `kConnectFailed`、
  `.invalid` の名前での `kResolveFailed`、listener が閉じたときの `kConnectionFailed`、ログに passphrase と宛先が出ないことを確かめます

ハードウェアのエンコーダー、AAC の先頭の遅れの実際の値、空き容量の不足は CI で確かめられないので、
`docs/testing/beta6-video.md` の B6-01、B6-16〜B6-19 の手順で実機で確かめます。実際の受信側（OBS、ffmpeg）での受信と、回線の断と遅れは B6-20〜B6-23 の手順で確かめます。
