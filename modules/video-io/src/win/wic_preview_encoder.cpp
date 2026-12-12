// SPDX-License-Identifier: AGPL-3.0-only
//
// wic_preview_encoder.h の実装。

#include "win/wic_preview_encoder.h"

#include <array>
#include <cstring>
#include <string>
#include <utility>

#include <objidl.h>
#include <oleauto.h>

#include "video_io_constants.h"
#include "win/d3d11_frame_handle.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

// 縮小の下地（不透明の黒）。
constexpr std::array<float, 4> kBlack{0.0F, 0.0F, 0.0F, 1.0F};

// JPEG に書く画素の 1 画素のバイト数（24bppBGR）。WIC の JPEG のエンコーダーはアルファを持てない。
constexpr std::size_t kBgrBytes = 3;
constexpr std::size_t kBgraBytes = 4;

}  // namespace

common::Result<std::unique_ptr<WicPreviewEncoder>, VideoIoError> WicPreviewEncoder::create(
    std::shared_ptr<GpuDevice> device) {
    if (!device) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    auto renderer = D3d11QuadRenderer::create(device->device());
    if (!renderer) {
        return common::make_unexpected(renderer.error());
    }
    return std::make_unique<WicPreviewEncoder>(std::move(device), std::move(renderer).value());
}

WicPreviewEncoder::WicPreviewEncoder(std::shared_ptr<GpuDevice> device,
                                     std::unique_ptr<D3d11QuadRenderer> renderer)
    : device_(std::move(device)), renderer_(std::move(renderer)) {}

common::Result<std::vector<std::uint8_t>, VideoIoError> WicPreviewEncoder::encode(
    const video::FrameRef& frame, video::Size size, std::size_t max_bytes) {
    if (size.width == 0 || size.height == 0) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }
    auto pixels = downscale(frame, size);
    if (!pixels) {
        return common::make_unexpected(pixels.error());
    }
    // 大きさの上限に収まるまで画質を下げる。番組の映像が細かい（文字の多い画面など）と、
    // 最初の画質では収まらないことがある。
    for (const float quality : kPreviewJpegQualities) {
        auto jpeg = to_jpeg(pixels.value(), size, quality);
        if (!jpeg) {
            return common::make_unexpected(jpeg.error());
        }
        if (jpeg.value().size() <= max_bytes) {
            return jpeg;
        }
    }
    return common::make_unexpected(VideoIoError::kEncodeFailed);
}

bool WicPreviewEncoder::prepare(video::Size size) {
    if (target_ && size_ == size) {
        return true;
    }
    target_ = make_render_texture(device_->device(), size);
    target_view_ = nullptr;
    staging_ = nullptr;
    if (!target_ || FAILED(device_->device().CreateRenderTargetView(target_.get(), nullptr,
                                                                    target_view_.put()))) {
        target_ = nullptr;
        return false;
    }
    D3D11_TEXTURE2D_DESC desc{};
    target_->GetDesc(&desc);
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device_->device().CreateTexture2D(&desc, nullptr, staging_.put()))) {
        target_ = nullptr;
        return false;
    }
    size_ = size;
    return true;
}

common::Result<std::vector<std::uint8_t>, VideoIoError> WicPreviewEncoder::downscale(
    const video::FrameRef& frame, video::Size size) {
    ID3D11Device& device = device_->device();
    ID3D11DeviceContext& context = device_->context();
    const auto lost_or = [&device](VideoIoError otherwise) {
        return is_device_lost(device.GetDeviceRemovedReason()) ? VideoIoError::kDeviceLost
                                                               : otherwise;
    };
    const auto* handle = dynamic_cast<const D3d11FrameHandle*>(frame.handle.get());
    if (handle == nullptr || frame.size.width == 0 || frame.size.height == 0) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }
    const MultithreadLock lock(context);
    if (!prepare(size)) {
        return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
    }
    const auto view = make_shader_view(device, handle->texture());
    if (!view) {
        return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
    }
    context.ClearRenderTargetView(target_view_.get(), kBlack.data());
    renderer_->begin(context, *target_view_, size);
    renderer_->draw(
        context, *view, frame.size,
        video::Rect{0.0, 0.0, static_cast<double>(frame.size.width),
                    static_cast<double>(frame.size.height)},
        video::Rect{0.0, 0.0, static_cast<double>(size.width), static_cast<double>(size.height)},
        1.0);
    renderer_->end(context);
    context.CopyResource(staging_.get(), target_.get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    // 読み出しは GPU の縮小が終わるまで待つ。合成スレッドの中の仕事で、ほかのスレッドは待たせない。
    if (FAILED(context.Map(staging_.get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
    }
    const std::size_t row_bytes = static_cast<std::size_t>(size.width) * kBgraBytes;
    std::vector<std::uint8_t> pixels(row_bytes * size.height);
    for (std::uint32_t row = 0; row < size.height; ++row) {
        std::memcpy(pixels.data() + row * row_bytes,
                    static_cast<const std::uint8_t*>(mapped.pData) +
                        static_cast<std::size_t>(row) * mapped.RowPitch,
                    row_bytes);
    }
    context.Unmap(staging_.get(), 0);
    return pixels;
}

common::Result<std::vector<std::uint8_t>, VideoIoError> WicPreviewEncoder::to_jpeg(
    const std::vector<std::uint8_t>& bgra, video::Size size, float quality) {
    if (!wic_ &&
        FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  winrt::guid_of<IWICImagingFactory>(), wic_.put_void()))) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    // 不透明の黒の上に描いたので、アルファは捨ててよい。
    const std::size_t pixel_count = static_cast<std::size_t>(size.width) * size.height;
    std::vector<std::uint8_t> bgr(pixel_count * kBgrBytes);
    for (std::size_t i = 0; i < pixel_count; ++i) {
        std::memcpy(bgr.data() + i * kBgrBytes, bgra.data() + i * kBgraBytes, kBgrBytes);
    }

    winrt::com_ptr<IStream> stream;
    winrt::com_ptr<IWICBitmapEncoder> encoder;
    winrt::com_ptr<IWICBitmapFrameEncode> frame;
    winrt::com_ptr<IPropertyBag2> options;
    if (FAILED(::CreateStreamOnHGlobal(nullptr, TRUE, stream.put())) ||
        FAILED(wic_->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, encoder.put())) ||
        FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(frame.put(), options.put()))) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }
    PROPBAG2 option{};
    std::wstring quality_name = L"ImageQuality";
    option.pstrName = quality_name.data();
    VARIANT value;
    ::VariantInit(&value);
    value.vt = VT_R4;
    value.fltVal = quality;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    const auto stride = static_cast<UINT>(size.width * kBgrBytes);
    if (FAILED(options->Write(1, &option, &value)) || FAILED(frame->Initialize(options.get())) ||
        FAILED(frame->SetSize(size.width, size.height)) || FAILED(frame->SetPixelFormat(&format)) ||
        format != GUID_WICPixelFormat24bppBGR ||
        FAILED(
            frame->WritePixels(size.height, stride, static_cast<UINT>(bgr.size()), bgr.data())) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }

    // 書いた長さは今の位置。HGLOBAL の大きさは確保の単位で切り上がっていることがある。
    ULARGE_INTEGER end{};
    const LARGE_INTEGER zero{};
    HGLOBAL memory = nullptr;
    if (FAILED(stream->Seek(zero, STREAM_SEEK_CUR, &end)) ||
        FAILED(::GetHGlobalFromStream(stream.get(), &memory))) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }
    const auto* data = static_cast<const std::uint8_t*>(::GlobalLock(memory));
    if (data == nullptr) {
        return common::make_unexpected(VideoIoError::kEncodeFailed);
    }
    std::vector<std::uint8_t> jpeg(data, data + static_cast<std::size_t>(end.QuadPart));
    ::GlobalUnlock(memory);
    return jpeg;
}

}  // namespace vocroz::video_io
