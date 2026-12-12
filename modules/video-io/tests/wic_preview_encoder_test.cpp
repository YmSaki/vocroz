// SPDX-License-Identifier: AGPL-3.0-only
//
// プレビューの JPEG の作成のテスト。WARP のデバイスで合成したフレームを縮小して JPEG にし、
// WIC で読み戻して大きさと色を確かめる。

#include <array>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <vector>

#include <gtest/gtest.h>
#include <wincodec.h>
#include <windows.h>
#include <winrt/base.h>

#include "vocroz/video/constants.h"
#include "vocroz/video/ports/compositor.h"
#include "vocroz/video/ports/preview_encoder.h"
#include "vocroz/video_io/factories.h"

#include "support/texture_writer.h"
#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io {
namespace {

using test::Bgra;
using test::make_solid_frame;
using video::ComposeItem;
using video::Rect;
using video::Size;
using video::VideoIoError;

/// 読み戻した JPEG（BGRA8、行の間に隙間なし）。
struct Decoded {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> bgra;

    [[nodiscard]] std::array<int, 3> bgr_at(std::uint32_t x, std::uint32_t y) const {
        const std::size_t offset = (static_cast<std::size_t>(y) * width + x) * 4;
        return {bgra[offset], bgra[offset + 1], bgra[offset + 2]};
    }
};

Decoded decode_jpeg(const std::vector<std::uint8_t>& jpeg) {
    winrt::com_ptr<IWICImagingFactory> factory;
    winrt::check_hresult(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                            winrt::guid_of<IWICImagingFactory>(),
                                            factory.put_void()));
    winrt::com_ptr<IWICStream> stream;
    winrt::check_hresult(factory->CreateStream(stream.put()));
    winrt::check_hresult(stream->InitializeFromMemory(const_cast<BYTE*>(jpeg.data()),
                                                      static_cast<DWORD>(jpeg.size())));
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::check_hresult(factory->CreateDecoderFromStream(
        stream.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put()));
    GUID container{};
    winrt::check_hresult(decoder->GetContainerFormat(&container));
    EXPECT_EQ(container, GUID_ContainerFormatJpeg);
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    winrt::check_hresult(decoder->GetFrame(0, frame.put()));
    winrt::com_ptr<IWICFormatConverter> converter;
    winrt::check_hresult(factory->CreateFormatConverter(converter.put()));
    winrt::check_hresult(converter->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA,
                                               WICBitmapDitherTypeNone, nullptr, 0.0,
                                               WICBitmapPaletteTypeCustom));
    Decoded decoded;
    winrt::check_hresult(converter->GetSize(&decoded.width, &decoded.height));
    decoded.bgra.resize(static_cast<std::size_t>(decoded.width) * decoded.height * 4);
    winrt::check_hresult(converter->CopyPixels(
        nullptr, decoded.width * 4, static_cast<UINT>(decoded.bgra.size()), decoded.bgra.data()));
    return decoded;
}

// JPEG の非可逆圧縮の誤差を許す（一様な色の中央の画素で見る）。
constexpr int kJpegTolerance = 12;

void expect_near_bgr(const std::array<int, 3>& actual, const std::array<int, 3>& expected) {
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(actual[i], expected[i], kJpegTolerance) << "channel " << i;
    }
}

class WicPreviewEncoderTest : public ::testing::Test {
protected:
    void SetUp() override {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        auto device = make_d3d11_gpu_device(GpuDriver::kWarp);
        ASSERT_TRUE(device);
        device_ = device.value();
        auto compositor = make_d3d11_compositor(device_);
        ASSERT_TRUE(compositor);
        compositor_ = std::move(compositor).value();
        auto encoder = make_wic_preview_encoder(device_);
        ASSERT_TRUE(encoder);
        encoder_ = std::move(encoder).value();
    }

    // 左半分が赤、右半分が緑の 1280×720 の番組の映像を合成する。
    video::FrameRef compose_program() {
        const video::VideoCanvas canvas{1280, 720, 30};
        const auto red = make_solid_frame(*device_, {8, 8}, Bgra{0, 0, 255, 255});
        const auto green = make_solid_frame(*device_, {8, 8}, Bgra{0, 255, 0, 255});
        const std::vector<ComposeItem> items{
            ComposeItem{red, Rect{0.0, 0.0, 8.0, 8.0}, Rect{0.0, 0.0, 640.0, 720.0}, 1.0},
            ComposeItem{green, Rect{0.0, 0.0, 8.0, 8.0}, Rect{640.0, 0.0, 640.0, 720.0}, 1.0},
        };
        auto frame = compositor_->compose(canvas, items);
        EXPECT_TRUE(frame);
        return frame.value();
    }

    std::shared_ptr<GpuDevice> device_;
    std::unique_ptr<video::Compositor> compositor_;
    std::unique_ptr<video::PreviewEncoder> encoder_;
};

TEST_F(WicPreviewEncoderTest, DownscalesProgramToPreviewJpeg) {
    const auto program = compose_program();
    const auto jpeg = encoder_->encode(program, video::kPreviewSize, video::kMaxPreviewJpegBytes);
    ASSERT_TRUE(jpeg);
    EXPECT_LE(jpeg.value().size(), video::kMaxPreviewJpegBytes);
    // JPEG の SOI と EOI。
    ASSERT_GE(jpeg.value().size(), 4U);
    EXPECT_EQ(jpeg.value()[0], 0xFF);
    EXPECT_EQ(jpeg.value()[1], 0xD8);
    EXPECT_EQ(jpeg.value()[jpeg.value().size() - 2], 0xFF);
    EXPECT_EQ(jpeg.value()[jpeg.value().size() - 1], 0xD9);

    const auto decoded = decode_jpeg(jpeg.value());
    EXPECT_EQ(decoded.width, video::kPreviewSize.width);
    EXPECT_EQ(decoded.height, video::kPreviewSize.height);
    expect_near_bgr(decoded.bgr_at(120, 135), {0, 0, 255});
    expect_near_bgr(decoded.bgr_at(360, 135), {0, 255, 0});
}

TEST_F(WicPreviewEncoderTest, FailsWhenJpegCannotFitTheLimit) {
    const auto program = compose_program();
    const auto jpeg = encoder_->encode(program, video::kPreviewSize, 16);
    ASSERT_FALSE(jpeg);
    EXPECT_EQ(jpeg.error(), VideoIoError::kEncodeFailed);
}

TEST_F(WicPreviewEncoderTest, EncodesRepeatedlyWithTheSameTargets) {
    // 合成スレッドは 10 fps で作り続けるので、2 回目以降も同じ結果になること。
    const auto program = compose_program();
    for (int i = 0; i < 3; ++i) {
        const auto jpeg =
            encoder_->encode(program, video::kPreviewSize, video::kMaxPreviewJpegBytes);
        ASSERT_TRUE(jpeg) << i;
        const auto decoded = decode_jpeg(jpeg.value());
        expect_near_bgr(decoded.bgr_at(120, 135), {0, 0, 255});
    }
}

}  // namespace
}  // namespace vocroz::video_io
