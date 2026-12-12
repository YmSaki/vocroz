// SPDX-License-Identifier: AGPL-3.0-only
//
// VideoPipeline の部品を video-io で作る（docs/adr/0046-video-architecture.md）。
// - ソースの取り込み（FrameSourceFactory）: 静止画は WIC、ウィンドウと画面は Windows Graphics
//   Capture。どれも今の GPU のデバイスでテクスチャを作る
// - 合成の部品（RendererFactory）: GPU のデバイスを作り直し、その上に合成とプレビューの部品を作る。
//   起動したときと、デバイスが失われたときに VideoProcessRuntime が呼ぶ
// - 録画のエンコーダー（RecordingEncoderFactory）: 今の GPU のデバイスで H.264 の、Media
//   Foundation で AAC のエンコーダーを作る。録画を始めるときにエンコードスレッドが呼ぶ
// 合成、キャプチャ、エンコードは同じデバイスを使う（テクスチャをデバイスの間で写さないため）。
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "vocroz/video/ports/frame_source_factory.h"
#include "vocroz/video/ports/recording_encoder_factory.h"
#include "vocroz/video_io/factories.h"

#include "renderer_factory.h"

namespace vocroz::pa_video::win {

/// video-io による部品の作成。
/// スレッド安全性: ソースと合成の部品の作成は pa-video のコントロールスレッドから、エンコーダーの
/// 作成はエンコードスレッドから呼ぶ。デバイスの差し替えと参照は排他する。
class VideoIoDevices final : public video::FrameSourceFactory,
                             public RendererFactory,
                             public video::RecordingEncoderFactory {
public:
    [[nodiscard]] common::Result<std::unique_ptr<video::FrameSource>, video::VideoIoError> create(
        const video::VideoSource& source, const std::string& media_folder,
        video::FrameSourceListener& listener) override;

    [[nodiscard]] std::optional<video::VideoPipeline::Renderer> create_renderer() override;

    [[nodiscard]] common::Result<std::unique_ptr<video::VideoEncoder>, video::VideoIoError>
    create_video_encoder(const video::VideoCanvas& canvas, std::uint32_t bitrate) override;
    [[nodiscard]] common::Result<std::unique_ptr<video::AudioEncoder>, video::VideoIoError>
    create_audio_encoder(std::uint32_t bitrate) override;

private:
    [[nodiscard]] std::shared_ptr<video_io::GpuDevice> device() const;

    mutable std::mutex device_mutex_;
    /// 今の GPU のデバイス。まだ作っていなければ nullptr。
    std::shared_ptr<video_io::GpuDevice> device_;
};

}  // namespace vocroz::pa_video::win
