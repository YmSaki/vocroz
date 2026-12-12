// SPDX-License-Identifier: AGPL-3.0-only
//
// 合成したフレームを H.264 にするポート。video-io の MfH264Encoder が実装する
// （docs/adr/0046-video-architecture.md の「エンコーダー」）。B
// フレームは使わないので、出てくる順が 表示の順になる。
#pragma once

#include <cstdint>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/video/frame_ref.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video {

/// 圧縮した映像のフレーム 1 枚。
struct EncodedVideoFrame {
    /// H.264 のバイト列（Annex B）。
    std::vector<std::uint8_t> data;
    /// タイムスタンプ（kVideoTimescale の刻み。エンジンのサンプル位置）。
    std::int64_t timestamp = 0;
    /// IDR フレーム。
    bool idr = false;
};

/// 映像のエンコーダー。
class VideoEncoder {
public:
    virtual ~VideoEncoder() = default;

    /// フレームを渡し、出てきた圧縮フレームを返す（エンコーダーの遅れで空のこともある）。
    /// @param frame     合成したフレーム
    /// @param timestamp フレームのタイムスタンプ（kVideoTimescale の刻み）
    /// @return 圧縮フレーム。失敗したら kEncodeFailed か kDeviceLost
    /// スレッド安全性: pa-video のエンコードスレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<std::vector<EncodedVideoFrame>, VideoIoError> encode(
        const FrameRef& frame, std::int64_t timestamp) = 0;

    /// 次のフレームを IDR フレームにする（録画のフラグメントの始めと、外部出力の送り直し）。
    /// スレッド安全性: pa-video のエンコードスレッドからだけ呼ぶ。
    virtual void request_idr() = 0;
};

}  // namespace vocroz::video
