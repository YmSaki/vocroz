// SPDX-License-Identifier: AGPL-3.0-only
//
// video の Compositor の Direct3D 11 の実装（docs/adr/0046-video-architecture.md の「GPU 合成」）。
// キャンバスの大きさの BGRA8 のテクスチャを黒で塗り、レイヤーを奥から順に、plan_composition() が
// 決めた範囲と不透明度で重ねる。位置、大きさ、クロップ、不透明度、Z-order の判断はドメインに
// あり、ここは描くだけにする。描くソースのない（LOST の）レイヤーはドメインが items から外すので、
// 何も描かれず透明になる。
//
// 合成したテクスチャは使い回す（毎周期 1080p のテクスチャを作らない）。エンコーダーの待ち行列と
// プレビューがまだ持っているテクスチャは使わず、空いているものに描く。
#pragma once

#include <memory>
#include <span>
#include <vector>

#include "vocroz/video/ports/compositor.h"

#include "win/d3d11_frame_handle.h"
#include "win/d3d11_gpu_device.h"
#include "win/d3d11_quad_renderer.h"

namespace vocroz::video_io {

/// Direct3D 11 による合成。
/// スレッド安全性: pa-video の合成スレッドからだけ使う。
class D3d11Compositor final : public video::Compositor {
public:
    /// @return 合成の部品。作れなければ kDeviceLost か kUnsupported
    [[nodiscard]] static common::Result<std::unique_ptr<D3d11Compositor>, video::VideoIoError>
    create(std::shared_ptr<GpuDevice> device);

    D3d11Compositor(std::shared_ptr<GpuDevice> device, std::unique_ptr<D3d11QuadRenderer> renderer);

    [[nodiscard]] common::Result<video::FrameRef, video::VideoIoError> compose(
        const video::VideoCanvas& canvas, std::span<const video::ComposeItem> items) override;

private:
    /// 使い回す描画先 1 枚。
    struct Target {
        std::shared_ptr<D3d11FrameHandle> handle;
        winrt::com_ptr<ID3D11RenderTargetView> view;
        video::Size size;
    };

    /// 空いている描画先を返す。なければ作る。作れなければ nullptr。
    Target* acquire_target(video::Size size);
    /// シェーダーから読めないフレームを、読めるテクスチャに写して読むビューを返す。
    winrt::com_ptr<ID3D11ShaderResourceView> copy_for_sampling(ID3D11Texture2D& texture,
                                                               std::size_t slot);

    std::shared_ptr<GpuDevice> device_;
    std::unique_ptr<D3d11QuadRenderer> renderer_;
    std::vector<Target> targets_;
    /// シェーダーから読めないフレームを写すテクスチャ（レイヤーの順に使い回す）。
    std::vector<winrt::com_ptr<ID3D11Texture2D>> copies_;
};

}  // namespace vocroz::video_io
