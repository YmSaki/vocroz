// SPDX-License-Identifier: AGPL-3.0-only
//
// video-io の中だけで使う定数。
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace vocroz::video_io {

/// 静止画の辺の長さの上限（画素）。Direct3D 11 の機能レベル 10 の 2D テクスチャの上限（8192）に
/// 合わせ、WARP を含むどのデバイスでも 1 枚のテクスチャにできるようにする。
/// 8192 x 8192 の BGRA8 で 256 MiB なので、読み込みのメモリもこれで抑えられる。
inline constexpr std::uint32_t kMaxStillImageEdge = 8192;

/// 静止画として開くファイルの拡張子（小文字）。WIC のデコーダーの形式（PNG、JPEG、BMP、GIF）も
/// 別に確かめるので、拡張子は一覧に載せるかどうかの目安と、ほかの種類のファイルを開かないための
/// 一次のふるい。
inline constexpr std::array<std::string_view, 5> kStillImageExtensions{".png", ".jpg", ".jpeg",
                                                                       ".bmp", ".gif"};

/// Windows Graphics Capture のフレームプールのバッファの数。1 枚を合成が使っている間に次の 1 枚を
/// 受け取れる最小の数。多くすると、合成が遅れたときに古いフレームが溜まり遅延が増える。
inline constexpr std::int32_t kCaptureFramePoolBuffers = 2;

/// 取り込みの対象の一覧から除く、VOCROZ の実行ファイル名（小文字）。自分の画面（プレビュー）を
/// 取り込むと合わせ鏡になり、本番の画面に操作の窓が映ってしまうため。
inline constexpr std::array<std::wstring_view, 3> kOwnExecutables{
    L"remote-pa.exe", L"pa-engine.exe", L"pa-video.exe"};

/// Windows Graphics Capture が使える最初の版（Windows 10 1903）の UniversalApiContract の版。
inline constexpr std::uint16_t kCaptureApiContractVersion = 8;

/// 取り込みの対象（ウィンドウ、モニター）がまだあるかを確かめる間隔。GraphicsCaptureItem の Closed
/// は、 対象を作ったスレッドにメッセージループがないと届かないことがあるので、自分でも確かめる。
/// 喪失をプレビューと通知に示すまでの遅れの上限になる。短くすると、モニターの列挙を頻繁に行う。
inline constexpr std::chrono::milliseconds kTargetCheckInterval{500};

/// 合成の描画先を使い回す枚数の上限。エンコーダーの待ち行列（2 枚）と、プレビューの作成中の
/// 1 枚と、今描いている 1 枚が同時にある。これを超えて空きがなければ、その周期の合成をやめて
/// フレームを捨てる（キャンバスの大きさのテクスチャを作り続けてメモリを使い切らないため）。
inline constexpr std::size_t kComposeTargetCount = 4;

/// プレビューの JPEG の画質（WIC の ImageQuality、0〜1）の試す順。上限の大きさに収まるまで下げる。
/// 480×270 の番組の映像なら、最初の画質でほぼ 40 KiB に収まる。
inline constexpr std::array<float, 5> kPreviewJpegQualities{0.85F, 0.7F, 0.55F, 0.4F, 0.25F};

/// D3D11 のデバイスの GPU のスレッドの優先度（IDXGIDevice::SetGPUThreadPriority、-7〜7）。
/// 負の値で、GPU が混んでいるときに、ほかのプロセス（音声の処理に関わるもの）に譲る。
/// 0 より大きい値は特権が要る。下げすぎると、合成が遅れてフレームを捨てる頻度が増える。
inline constexpr std::int32_t kGpuThreadPriority = -4;

/// QPC の時刻に直すときの、Windows Graphics Capture の時刻（100 ns 単位）の 1 秒の値。
inline constexpr std::int64_t kHundredNanosecondsPerSecond = 10'000'000;

/// 録画の書き出しを止める空き容量の下限（64 MiB）。音声の録音（modules/media の
/// kMinFreeDiskBytes、docs/adr/0043-recording-and-media-player.md）と同じ値にする
/// （docs/adr/0046-video-architecture.md）。空きを使い切ると、索引の書き込みと閉じる処理まで
/// 失敗するうえ、OS とほかのアプリの動作に要る空きもなくなるため。
inline constexpr std::uint64_t kMinRecordingFreeDiskBytes = 64ULL * 1024 * 1024;

/// SRT の接続を待つ上限（ms、宛先のアドレス 1 つあたり）。libsrt の既定（3 秒）と同じ。
/// 外部出力の送信スレッドはこの間待つが、音声の処理とは別のスレッドなので音声は止まらない。
inline constexpr int kSrtConnectTimeoutMs = 3000;

/// ホスト名を解決したアドレスのうち、接続を試す数の上限。IPv6 と IPv4 の両方があるときに
/// どちらでも待ち受けている受信側に届くようにしつつ、停止と終了の待ちを
/// kSrtConnectTimeoutMs の数倍に抑える。
inline constexpr int kSrtMaxConnectAttempts = 2;

/// SRT の 1 回の送信で渡すバイト数。live モードのペイロードの既定（1316 バイト）で、MPEG-TS の
/// パケット 7 つ分。受信側（OBS、ffmpeg など）はこの大きさを前提にする。
inline constexpr std::size_t kSrtChunkBytes = 1316;

}  // namespace vocroz::video_io
