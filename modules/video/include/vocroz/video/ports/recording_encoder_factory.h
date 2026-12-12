// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画を始めるたびに、映像と音声のエンコーダーを作るポート。pa-video のコンポジションルートが
// video-io の MfH264Encoder と MfAacEncoder で実装する（docs/adr/0046-video-architecture.md の
// 「エンコーダー」）。エンコーダーは合成と同じ GPU のデバイスを使うので、デバイスを作り直したら
// 新しいデバイスで作る。
#pragma once

#include <cstdint>
#include <memory>

#include "vocroz/common/result.h"
#include "vocroz/video/ports/audio_encoder.h"
#include "vocroz/video/ports/video_encoder.h"
#include "vocroz/video/video_canvas.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video {

/// 録画のエンコーダーの作成。
/// スレッド安全性: pa-video のエンコードスレッドから呼ぶ（Media Foundation の部品は、それを使う
/// スレッドで作る）。
class RecordingEncoderFactory {
public:
    virtual ~RecordingEncoderFactory() = default;

    /// H.264 のエンコーダーを作る（低遅延、B フレームなし、IDR は求めたときと 1 秒ごと、
    /// 固定のビットレート）。
    /// @param canvas  映像の大きさとフレームレート
    /// @param bitrate ビットレート（bps）
    /// @return エンコーダー。H.264 のエンコーダーがこの PC になければ kUnsupported、GPU の
    ///         デバイスが失われていれば kDeviceLost、それ以外の失敗は kEncodeFailed
    [[nodiscard]] virtual common::Result<std::unique_ptr<VideoEncoder>, VideoIoError>
    create_video_encoder(const VideoCanvas& canvas, std::uint32_t bitrate) = 0;

    /// AAC-LC のエンコーダーを作る（48 kHz、ステレオ）。
    /// @param bitrate ビットレート（bps）
    /// @return エンコーダー。AAC のエンコーダーがこの PC になければ kUnsupported、それ以外の
    ///         失敗は kEncodeFailed
    [[nodiscard]] virtual common::Result<std::unique_ptr<AudioEncoder>, VideoIoError>
    create_audio_encoder(std::uint32_t bitrate) = 0;
};

}  // namespace vocroz::video
