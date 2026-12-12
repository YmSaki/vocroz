// SPDX-License-Identifier: AGPL-3.0-only
//
// BGRA8 から NV12（BT.709、リミテッドレンジ）への変換のテスト。WARP のデバイスで 1 色のフレームを
// 変換し、Y と Cb、Cr の値を BT.709 の式で求めた値と比べる。ビデオプロセッサーを使えない環境
// （ビデオの機能のない WARP）ではスキップする。

#include "win/d3d11_nv12_converter.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>

#include <gtest/gtest.h>
#include <winrt/base.h>

#include "vocroz/video_io/factories.h"

#include "support/texture_writer.h"
#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io {
namespace {

using test::Bgra;
using test::make_striped_texture;
using test::TextureUse;
using video::Size;
using video::VideoIoError;

constexpr Size kSize{16, 16};

// ドライバーごとの丸めと補間の差を許す。
constexpr int kTolerance = 4;

struct Yuv {
    int y = 0;
    int cb = 0;
    int cr = 0;
};

// NV12 のテクスチャの中央の画素の Y と、その画素を含む 2×2 の Cb、Cr を読む。
std::optional<Yuv> read_center(GpuDevice& device, ID3D11Texture2D& texture) {
    D3D11_TEXTURE2D_DESC desc{};
    texture.GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    winrt::com_ptr<ID3D11Texture2D> staging;
    if (FAILED(device.device().CreateTexture2D(&desc, nullptr, staging.put()))) {
        return std::nullopt;
    }
    device.context().CopyResource(staging.get(), &texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(device.context().Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return std::nullopt;
    }
    const auto* data = static_cast<const std::uint8_t*>(mapped.pData);
    const std::uint32_t x = desc.Width / 2;
    const std::uint32_t y = desc.Height / 2;
    // NV12 は Y の面（高さ分の行）の後に、Cb と Cr を交互に並べた半分の高さの面が続く。
    const std::uint8_t* chroma = data + static_cast<std::size_t>(mapped.RowPitch) * desc.Height;
    Yuv yuv;
    yuv.y = data[static_cast<std::size_t>(y) * mapped.RowPitch + x];
    const std::size_t chroma_offset =
        static_cast<std::size_t>(y / 2) * mapped.RowPitch + static_cast<std::size_t>(x / 2) * 2;
    yuv.cb = chroma[chroma_offset];
    yuv.cr = chroma[chroma_offset + 1];
    device.context().Unmap(staging.get(), 0);
    return yuv;
}

class D3d11Nv12ConverterTest : public ::testing::Test {
protected:
    void SetUp() override {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        auto device = make_d3d11_gpu_device(GpuDriver::kWarp);
        ASSERT_TRUE(device);
        device_ = device.value();
        auto converter = D3d11Nv12Converter::create(device_, kSize);
        if (!converter && converter.error() == VideoIoError::kUnsupported) {
            GTEST_SKIP() << "この環境の D3D11 はビデオプロセッサーで NV12 に変換できない";
        }
        ASSERT_TRUE(converter);
        converter_ = std::move(converter).value();
    }

    std::optional<Yuv> convert(Bgra color) {
        auto source = make_striped_texture(*device_, kSize, {color}, TextureUse::kRenderTarget);
        auto target = make_nv12_texture(device_->device(), kSize);
        if (!target) {
            ADD_FAILURE() << "NV12 のテクスチャを作れない";
            return std::nullopt;
        }
        const auto converted = converter_->convert(*source, *target);
        if (!converted) {
            ADD_FAILURE() << "変換に失敗した";
            return std::nullopt;
        }
        return read_center(*device_, *target);
    }

    std::shared_ptr<GpuDevice> device_;
    std::unique_ptr<D3d11Nv12Converter> converter_;
};

TEST_F(D3d11Nv12ConverterTest, ConvertsWhiteAndBlackToLimitedRange) {
    const auto white = convert(Bgra{255, 255, 255, 255});
    ASSERT_TRUE(white);
    EXPECT_NEAR(white->y, 235, kTolerance);
    EXPECT_NEAR(white->cb, 128, kTolerance);
    EXPECT_NEAR(white->cr, 128, kTolerance);

    const auto black = convert(Bgra{0, 0, 0, 255});
    ASSERT_TRUE(black);
    EXPECT_NEAR(black->y, 16, kTolerance);
    EXPECT_NEAR(black->cb, 128, kTolerance);
    EXPECT_NEAR(black->cr, 128, kTolerance);
}

TEST_F(D3d11Nv12ConverterTest, UsesBt709Matrix) {
    // BT.709: Y = 16 + 219 × 0.2126、Cb = 128 − 224 × 0.1146、Cr = 128 + 224 × 0.5。
    // BT.601 の行列なら Y は 81 になるので、行列の取り違えを見分けられる。
    const auto red = convert(Bgra{0, 0, 255, 255});
    ASSERT_TRUE(red);
    EXPECT_NEAR(red->y, 63, kTolerance);
    EXPECT_NEAR(red->cb, 102, kTolerance);
    EXPECT_NEAR(red->cr, 240, kTolerance);
}

TEST(D3d11Nv12ConverterCreateTest, RejectsOddSizes) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    auto device = make_d3d11_gpu_device(GpuDriver::kWarp);
    ASSERT_TRUE(device);
    const auto converter = D3d11Nv12Converter::create(device.value(), Size{15, 16});
    ASSERT_FALSE(converter);
    EXPECT_EQ(converter.error(), VideoIoError::kUnsupported);
}

}  // namespace
}  // namespace vocroz::video_io
