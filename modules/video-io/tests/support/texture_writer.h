// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用: 1 色で塗った BGRA8 のテクスチャを作る。合成と変換の入力を、画像ファイルやキャプチャ
// なしで用意するため。
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <d3d11.h>
#include <winrt/base.h>

#include "vocroz/video/frame_ref.h"
#include "vocroz/video/geometry.h"

#include "win/d3d11_frame_handle.h"
#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io::test {

/// 乗算済みアルファの B、G、R、A。
using Bgra = std::array<std::uint8_t, 4>;

/// テクスチャの作り方。
enum class TextureUse {
    /// シェーダーから読める（静止画のソースと同じ）。
    kShaderReadable,
    /// シェーダーから読めない（Windows Graphics Capture のフレームと同じ）。
    kCopyOnly,
    /// 描画先にも読み元にもなる（合成の描画先と同じ）。
    kRenderTarget,
};

/// 左から順に、columns の色で等しい幅の縦の帯に塗った BGRA8 のテクスチャを作る。
/// 失敗したら winrt::hresult_error を投げる。
inline winrt::com_ptr<ID3D11Texture2D> make_striped_texture(GpuDevice& device, video::Size size,
                                                            const std::vector<Bgra>& columns,
                                                            TextureUse use) {
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size.width) * size.height * 4);
    for (std::uint32_t y = 0; y < size.height; ++y) {
        for (std::uint32_t x = 0; x < size.width; ++x) {
            const Bgra& color = columns[static_cast<std::size_t>(x) * columns.size() / size.width];
            const std::size_t offset = (static_cast<std::size_t>(y) * size.width + x) * 4;
            for (std::size_t i = 0; i < 4; ++i) {
                pixels[offset + i] = color[i];
            }
        }
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    switch (use) {
        case TextureUse::kShaderReadable:
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            break;
        case TextureUse::kCopyOnly:
            desc.BindFlags = 0;
            break;
        case TextureUse::kRenderTarget:
            desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            break;
    }
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = pixels.data();
    data.SysMemPitch = size.width * 4;
    winrt::com_ptr<ID3D11Texture2D> texture;
    winrt::check_hresult(device.device().CreateTexture2D(&desc, &data, texture.put()));
    return texture;
}

/// 1 色で塗ったフレームを作る。
inline video::FrameRef make_solid_frame(GpuDevice& device, video::Size size, Bgra color,
                                        TextureUse use = TextureUse::kShaderReadable) {
    return video::FrameRef{
        std::make_shared<D3d11FrameHandle>(make_striped_texture(device, size, {color}, use)), size,
        0};
}

}  // namespace vocroz::video_io::test
