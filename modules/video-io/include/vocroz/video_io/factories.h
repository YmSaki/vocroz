// SPDX-License-Identifier: AGPL-3.0-only
//
// video-io のアダプター（Direct3D 11、Windows Graphics Capture、WIC、Media Foundation、libsrt）の
// ファクトリー関数。
// 具象クラスは公開せず、コンポジションルート（pa-video）はここから video のポートとして受け取る
// （AGENTS.md 5.1、docs/adr/0046-video-architecture.md）。Windows でだけ定義がある。
//
// COM: ここの関数は、COM を MTA で初期化したスレッドから呼ぶ（pa-video のコントロールスレッド。
// エンコーダーはエンコードスレッド）。WIC と Media Foundation の生成と、Windows Graphics Capture の
// 対象の作成に COM が要るため。
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string_view>

#include "vocroz/common/ports/logger.h"
#include "vocroz/common/result.h"
#include "vocroz/video/ports/audio_encoder.h"
#include "vocroz/video/ports/capture_target_catalog.h"
#include "vocroz/video/ports/compositor.h"
#include "vocroz/video/ports/frame_source.h"
#include "vocroz/video/ports/frame_source_listener.h"
#include "vocroz/video/ports/preview_encoder.h"
#include "vocroz/video/ports/recording_storage.h"
#include "vocroz/video/ports/stream_publisher_factory.h"
#include "vocroz/video/ports/video_encoder.h"
#include "vocroz/video/video_canvas.h"
#include "vocroz/video/video_io_error.h"
#include "vocroz/video/video_source.h"

namespace vocroz::video_io {

/// キャプチャ、合成、エンコードが共有する Direct3D 11 のデバイス。中身は video-io の中だけが知る。
/// ドメインのポートに D3D11 の型を出さず、コンポジションルートが部品の間で受け渡すための型。
class GpuDevice;

/// Direct3D 11 のデバイスの種類。
enum class GpuDriver {
    /// GPU。DXGI の高性能の優先で選んだアダプターを使う。本番で使う。
    kHardware,
    /// ソフトウェア描画（WARP）。GPU も画面もない CI のテストで使う。
    kWarp,
};

/// Direct3D 11 のデバイスを作る。BGRA のテクスチャを扱え、複数のスレッド（キャプチャの到着、
/// 合成、エンコード）から使えるようにマルチスレッドの保護を有効にする。
/// @param driver デバイスの種類
/// @return デバイス。作れなければ kUnsupported
/// スレッド安全性: pa-video
/// のコントロールスレッドから呼ぶ。返したデバイスはどのスレッドからも使える。
[[nodiscard]] common::Result<std::shared_ptr<GpuDevice>, video::VideoIoError> make_d3d11_gpu_device(
    GpuDriver driver);

/// Windows Graphics Capture で取り込める対象（ウィンドウ、画面）の一覧を作る。
/// ウィンドウは表示中で、クロークされておらず、タイトルがあり、VOCROZ 自身の窓（このプロセスと、
/// remote-pa、pa-engine、pa-video の窓）でないもの。画面はモニターのデバイス名と解像度。
/// @return 一覧。Windows 10 1903 より古い OS では list_targets() が kUnsupported を返す
/// スレッド安全性: pa-video のコントロールスレッドから呼ぶ。
[[nodiscard]] std::unique_ptr<video::CaptureTargetCatalog> make_wgc_capture_target_catalog();

/// ウィンドウか画面を Windows Graphics Capture で取り込むソースを作り、取り込みを始める。
/// ウィンドウは実行ファイル名とタイトルが一致する最初の窓を、画面はデバイス名が一致するモニターを
/// 選ぶ。見つからなくても、ほかの窓やモニターへは切り替えない。
/// フレームは最新の 1 枚だけを持ち（メールボックス）、Windows 11 では黄色い枠を出さない。
/// マウスカーソルを含めるかは source.capture_cursor に従う（Windows 10 2004 より古い OS
/// では常に含む）。 対象が失われたら（ウィンドウが閉じた、モニターが外れた）listener に 1
/// 回だけ知らせ、以後 latest_frame() は std::nullopt を返す。
/// @param device   フレームのテクスチャを作るデバイス
/// @param source   取り込む対象。kind は kWindow か kDisplay
/// @param listener 喪失を知らせる先。返したソースより長く生存させる。OS
/// のスレッドプールから呼ばれる
/// @return ソース。Windows 10 1903 より古い OS では kUnsupported、対象が見つからないか kind が
///         静止画なら kSourceUnavailable、デバイスが失われていれば kDeviceLost
/// スレッド安全性: pa-video のコントロールスレッドから呼ぶ。返したソースの破棄もコントロール
/// スレッドで行う（喪失の通知の途中なら、終わるまで待つ）。
[[nodiscard]] common::Result<std::unique_ptr<video::FrameSource>, video::VideoIoError>
make_wgc_frame_source(std::shared_ptr<GpuDevice> device, const video::VideoSource& source,
                      video::FrameSourceListener& listener);

/// メディアフォルダの中の静止画を WIC で読み込み、1 回だけテクスチャにしたソースを作る。
/// 形式は PNG、JPEG、BMP、GIF（最初のフレーム）で、辺の長さは 8192 px まで。画素はアルファを
/// 乗算済みの BGRA8 にする。読み込みは生成のときに 1 回だけなので、喪失は起きない。
/// UI から任意のパスを受け取らないよう、メディアフォルダの外（絶対パス、".."、外を指すリンク）は
/// 開かない（docs/adr/0043-recording-and-media-player.md と同じ理由）。
/// @param device        テクスチャを作るデバイス
/// @param media_folder  メディアフォルダ
/// @param relative_path メディアフォルダからの相対パス（区切りは "/"、UTF-8）
/// @return ソース。パスがメディアフォルダの外を指すか、ファイルがない、形式か大きさが対応外、
///         壊れていれば kSourceUnavailable。WIC を使えなければ kUnsupported、デバイスが失われて
///         いれば kDeviceLost
/// スレッド安全性: pa-video のコントロールスレッドから呼ぶ（ファイルの読み込みでブロックする）。
/// 返したソースの latest_frame() はどのスレッドからも呼べる。
[[nodiscard]] common::Result<std::unique_ptr<video::FrameSource>, video::VideoIoError>
make_wic_still_image_source(std::shared_ptr<GpuDevice> device,
                            const std::filesystem::path& media_folder,
                            std::string_view relative_path);

/// Direct3D 11 で合成する部品を作る。キャンバスの大きさの BGRA8 のテクスチャを黒で塗り、
/// レイヤーを奥から順に、位置、大きさ、クロップ、不透明度のとおりに重ねる。
/// 合成したテクスチャは数枚を使い回し、エンコーダーとプレビューが使い終えたものに描く。
/// @param device 合成に使うデバイス。キャプチャのソースと同じデバイスを渡す
/// @return 部品。シェーダーを作れなければ kUnsupported、デバイスが失われていれば kDeviceLost
/// スレッド安全性: pa-video のコントロールスレッドから呼ぶ。返した部品は合成スレッドだけが使う。
[[nodiscard]] common::Result<std::unique_ptr<video::Compositor>, video::VideoIoError>
make_d3d11_compositor(std::shared_ptr<GpuDevice> device);

/// 合成したフレームを GPU で縮小し、WIC で JPEG にするプレビューの部品を作る。
/// 大きさの上限を超えたら画質を下げて作り直す。
/// @param device 縮小に使うデバイス。合成と同じデバイスを渡す
/// @return 部品。シェーダーを作れなければ kUnsupported、デバイスが失われていれば kDeviceLost
/// スレッド安全性: pa-video のコントロールスレッドから呼ぶ。返した部品は合成スレッドだけが使い、
/// そのスレッドで COM を初期化しておく（WIC の生成に要る）。
[[nodiscard]] common::Result<std::unique_ptr<video::PreviewEncoder>, video::VideoIoError>
make_wic_preview_encoder(std::shared_ptr<GpuDevice> device);

/// 合成したフレームを H.264 にするエンコーダーを Media Foundation で作る。合成と同じ GPU の
/// ハードウェアエンコーダーを先に探し、なければ Windows に付属するソフトウェアのエンコーダーを
/// 使う。低遅延、B フレームなし、固定のビットレートで、GOP は 1 秒。合成した BGRA のフレームは
/// GPU で NV12（BT.709、リミテッドレンジ）にして渡す。
/// @param device  合成と同じデバイス
/// @param canvas  大きさとフレームレート（幅と高さは偶数）
/// @param bitrate ビットレート（bps）
/// @return エンコーダー。Media Foundation か H.264 のエンコーダーか NV12 への変換がなければ
///         kUnsupported、デバイスが失われていれば kDeviceLost、それ以外の失敗は kEncodeFailed
/// スレッド安全性: pa-video のエンコードスレッドから呼び、返したエンコーダーもそのスレッドだけが
/// 使う。
[[nodiscard]] common::Result<std::unique_ptr<video::VideoEncoder>, video::VideoIoError>
make_mf_h264_encoder(std::shared_ptr<GpuDevice> device, const video::VideoCanvas& canvas,
                     std::uint32_t bitrate);

/// 48 kHz、ステレオの音声を AAC-LC にするエンコーダーを Media Foundation（Windows に付属する
/// AAC エンコーダー）で作る。
/// @param bitrate 求めるビットレート（bps）。Windows の AAC エンコーダーが選べる値（96、128、
///                160、192 kbps）のうち、これを超えない最も高いものにする
/// @return エンコーダー。Media Foundation か AAC のエンコーダーがなければ kUnsupported、
///         それ以外の失敗は kEncodeFailed
/// スレッド安全性: pa-video のエンコードスレッドから呼び、返したエンコーダーもそのスレッドだけが
/// 使う。
[[nodiscard]] common::Result<std::unique_ptr<video::AudioEncoder>, video::VideoIoError>
make_mf_aac_encoder(std::uint32_t bitrate);

/// 録画のファイルの置き場所（ファイルの作成と開き直し、録画中の目印）を作る。
/// 書き出しは OS に渡すまでにし、断片ごとにディスクと同期しない。書くたびにボリュームの空きを
/// 調べ、下限（64 MiB）を下回るなら書かずに kDiskFull を返す。
/// スレッド安全性: どのスレッドで作ってもよい。返した部品は録画の書き出しスレッドだけが使う。
[[nodiscard]] std::unique_ptr<video::RecordingStorage> make_win32_recording_storage();

/// 外部出力の受信側に libsrt で接続する部品を作る（V8）。SRT の caller、live モードで、AES の
/// passphrase を必ず設定し、暗号化していない受信側には接続しない。接続は宛先のアドレスごとに
/// 3 秒まで待つ。送信は待たず、送信のバッファがいっぱいなら kBufferFull を返す。
/// passphrase と stream ID はログに出さない。
/// @param logger 接続の結果を記録する先。返した部品より長く生存させる
/// スレッド安全性: コンポジションルートで作る。connect() と、返した送信の部品は外部出力の
/// 送信スレッドだけが使う。
[[nodiscard]] std::unique_ptr<video::StreamPublisherFactory> make_srt_stream_publisher_factory(
    common::Logger& logger);

}  // namespace vocroz::video_io
