// SPDX-License-Identifier: AGPL-3.0-only
//
// video の PreviewEncoder の実装（docs/adr/0046-video-architecture.md の「Production Editor と
// プレビュー」）。合成したフレームを GPU で縮小し（D3d11QuadRenderer）、CPU に読み出して WIC で
// JPEG にする。大きさの上限を超えたら画質を下げて作り直す。
// 縮小を GPU で行うのは、1080p のフレームを丸ごと CPU に読み出さないため（読み出しは
// 480×270 の 0.5 MB で済む）。
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <wincodec.h>

#include "vocroz/video/ports/preview_encoder.h"

#include "win/d3d11_gpu_device.h"
#include "win/d3d11_quad_renderer.h"

namespace vocroz::video_io {

/// プレビューの JPEG の作成。
/// スレッド安全性: pa-video の合成スレッドからだけ使う。そのスレッドで COM を初期化しておく
/// （WIC の生成に要る）。
class WicPreviewEncoder final : public video::PreviewEncoder {
public:
    /// @return 作れなければ kDeviceLost か kUnsupported
    [[nodiscard]] static common::Result<std::unique_ptr<WicPreviewEncoder>, video::VideoIoError>
    create(std::shared_ptr<GpuDevice> device);

    WicPreviewEncoder(std::shared_ptr<GpuDevice> device,
                      std::unique_ptr<D3d11QuadRenderer> renderer);

    [[nodiscard]] common::Result<std::vector<std::uint8_t>, video::VideoIoError> encode(
        const video::FrameRef& frame, video::Size size, std::size_t max_bytes) override;

private:
    /// 縮小したフレームを BGRA8 で読み出す（行の間に隙間なし）。
    common::Result<std::vector<std::uint8_t>, video::VideoIoError> downscale(
        const video::FrameRef& frame, video::Size size);
    /// 縮小の描画先と読み出しのテクスチャを size に合わせて用意する。
    bool prepare(video::Size size);
    /// BGRA8 の画素を画質 quality の JPEG にする。
    common::Result<std::vector<std::uint8_t>, video::VideoIoError> to_jpeg(
        const std::vector<std::uint8_t>& bgra, video::Size size, float quality);

    std::shared_ptr<GpuDevice> device_;
    std::unique_ptr<D3d11QuadRenderer> renderer_;
    video::Size size_;
    winrt::com_ptr<ID3D11Texture2D> target_;
    winrt::com_ptr<ID3D11RenderTargetView> target_view_;
    winrt::com_ptr<ID3D11Texture2D> staging_;
    winrt::com_ptr<IWICImagingFactory> wic_;
};

}  // namespace vocroz::video_io
