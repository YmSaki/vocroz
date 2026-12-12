# video-io

`video` のポートを Windows の API で実装する、アダプターレイヤーのモジュールです（[ADR-0046](../../docs/adr/0046-video-architecture.md)）。
キャプチャ、合成、エンコードが同じ Direct3D 11 のデバイスとテクスチャを共有するので、映像の入出力の実装をこのモジュールにまとめます。
Windows でだけビルドします（Linux では `CMakeLists.txt` の先頭で抜けます）。

## 責務

今あるもの（V4）:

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

V5〜V8 で足すもの: 合成（`D3d11Compositor`）、プレビューの JPEG、H.264 と AAC のエンコード、録画ファイル、SRT の送信。

持たない責務: ソースの状態（`LOST`、`UNSUPPORTED`）とフレームを捨てる規則の判断（`video`）、
静止画の一覧の作成とコマンドの適用（`session` と `pa-engine`）。

## 公開 API

| ヘッダー | 内容 | 呼ぶスレッド |
| --- | --- | --- |
| `vocroz/video_io/factories.h` | `make_d3d11_gpu_device()`、`make_wgc_capture_target_catalog()`、`make_wgc_frame_source()`、`make_wic_still_image_source()` | COM を MTA で初期化した `pa-video` のコントロールスレッド |

具象クラスは公開しません（AGENTS.md 5.1）。フレームの実体（`D3d11FrameHandle`）は `src/win/` にあり、合成（V5）だけが中身を読みます。

## 依存してよいモジュール

`video`、`common`（AGENTS.md 4.2）。外部ライブラリは使わず、Windows SDK の C++/WinRT、Direct3D 11、DXGI、WIC、DWM を使います。

## テスト

`video_io_tests` は Windows の CI で動きます。デバイスは WARP で作るので GPU は要りません。

- 静止画: テストの中で WIC で画像を書き、読み込んだテクスチャの画素（乗算済みアルファ、GIF の最初のフレーム）、
  大きさの上限、フォルダの外のパスと偽った形式を受け付けないことを確かめます
- ウィンドウ: テストの中で 1 色の窓を出して取り込み、中央の画素と、窓を閉じたときの喪失の通知を確かめます
- 画面と一覧: 最初のモニターを取り込めることと、一覧に自分の窓が載らないことを確かめます

Windows Graphics Capture を使えない環境（デスクトップのないセッションなど）では、ウィンドウと画面のテストはスキップします。
実機での確認は [docs/testing/beta6-video.md](../../docs/testing/beta6-video.md) にあります。
