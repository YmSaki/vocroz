// SPDX-License-Identifier: AGPL-3.0-only
//
// 外部出力の MPEG-TS のバイト列を送るポート。video-io の SrtStreamPublisher が実装する
// （docs/adr/0046-video-architecture.md の「外部出力」）。暗号化の設定がなければ組み立てられない
// 実装にし、平文で送る経路を持たない。
#pragma once

#include <cstdint>
#include <span>

#include "vocroz/common/result.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video {

/// 外部出力の送信。
class StreamPublisher {
public:
    virtual ~StreamPublisher() = default;

    /// MPEG-TS のパケット（188 バイトの倍数）を送る。待たない。
    /// @return 送信のバッファがいっぱいなら kBufferFull（FrameDropPolicy::decide_publish() で
    ///         次の IDR フレームまで捨てる）。接続が切れたら kConnectionFailed
    /// スレッド安全性: pa-video の外部出力の送信スレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<void, VideoIoError> send(
        std::span<const std::uint8_t> packets) = 0;
};

}  // namespace vocroz::video
