// SPDX-License-Identifier: AGPL-3.0-only
//
// video-io の中だけで使う定数。
#pragma once

#include <array>
#include <chrono>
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

/// QPC の時刻に直すときの、Windows Graphics Capture の時刻（100 ns 単位）の 1 秒の値。
inline constexpr std::int64_t kHundredNanosecondsPerSecond = 10'000'000;

}  // namespace vocroz::video_io
