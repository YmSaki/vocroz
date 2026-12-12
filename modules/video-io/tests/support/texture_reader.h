// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用: D3D11 のテクスチャの画素を CPU
// に読み出す。取り込んだフレームの中身を画素で確かめるため。
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

#include <d3d11.h>
#include <winrt/base.h>

#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io::test {

/// 読み出した BGRA8 の画素。
struct Pixels {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> bgra;  // 行の間に隙間なし

    /// (x, y) の画素の B、G、R、A。
    [[nodiscard]] std::array<std::uint8_t, 4> at(std::uint32_t x, std::uint32_t y) const {
        const std::size_t offset = (static_cast<std::size_t>(y) * width + x) * 4;
        return {bgra[offset], bgra[offset + 1], bgra[offset + 2], bgra[offset + 3]};
    }
};

/// テクスチャを CPU から読めるテクスチャに写し、画素を読み出す。
/// @return 読めなければ std::nullopt
inline std::optional<Pixels> read_pixels(GpuDevice& device, ID3D11Texture2D& texture) {
    D3D11_TEXTURE2D_DESC desc{};
    texture.GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0;
    winrt::com_ptr<ID3D11Texture2D> staging;
    if (FAILED(device.device().CreateTexture2D(&desc, nullptr, staging.put()))) {
        return std::nullopt;
    }
    ID3D11DeviceContext& context = device.context();
    context.CopyResource(staging.get(), &texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context.Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return std::nullopt;
    }
    Pixels pixels{
        desc.Width, desc.Height,
        std::vector<std::uint8_t>(static_cast<std::size_t>(desc.Width) * desc.Height * 4)};
    for (std::uint32_t row = 0; row < desc.Height; ++row) {
        std::memcpy(pixels.bgra.data() + static_cast<std::size_t>(row) * desc.Width * 4,
                    static_cast<const std::uint8_t*>(mapped.pData) +
                        static_cast<std::size_t>(row) * mapped.RowPitch,
                    static_cast<std::size_t>(desc.Width) * 4);
    }
    context.Unmap(staging.get(), 0);
    return pixels;
}

}  // namespace vocroz::video_io::test
