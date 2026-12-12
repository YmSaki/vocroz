// SPDX-License-Identifier: AGPL-3.0-only
//
// d3d11_nv12_converter.h の実装。

#include "win/d3d11_nv12_converter.h"

#include <utility>

#include "win/d3d11_quad_renderer.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

// ビデオプロセッサーの列挙に渡すフレームレート。変換の能力の問い合わせにだけ使い、変換の結果には
// 影響しない（1 枚ずつ Blt するので、ドライバーのフレームレートの変換は使わない）。
constexpr DXGI_RATIONAL kNominalRate{30, 1};

// 入力は合成の描画先（BGRA8、アルファは不透明）。フルレンジの RGB として扱う。
// 出力は BT.709 のリミテッドレンジ（Y は 16〜235）。H.264 のエンコーダーとプレーヤーの多くが
// 前提にする色空間で、録画と外部出力の映像の色をプレーヤーの表示と揃えるため。
D3D11_VIDEO_PROCESSOR_COLOR_SPACE input_color_space() noexcept {
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE space{};
    space.Usage = 0;         // 再生用
    space.RGB_Range = 0;     // 0〜255
    space.YCbCr_Matrix = 1;  // BT.709
    space.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
    return space;
}

D3D11_VIDEO_PROCESSOR_COLOR_SPACE output_color_space() noexcept {
    D3D11_VIDEO_PROCESSOR_COLOR_SPACE space{};
    space.Usage = 0;
    space.RGB_Range = 0;
    space.YCbCr_Matrix = 1;  // BT.709
    space.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
    return space;
}

bool supports(ID3D11VideoProcessorEnumerator& enumerator, DXGI_FORMAT format, UINT flag) {
    UINT support = 0;
    return SUCCEEDED(enumerator.CheckVideoProcessorFormat(format, &support)) &&
           (support & flag) != 0;
}

}  // namespace

common::Result<std::unique_ptr<D3d11Nv12Converter>, VideoIoError> D3d11Nv12Converter::create(
    std::shared_ptr<GpuDevice> device, video::Size size) {
    if (!device || size.width == 0 || size.height == 0 || size.width % 2 != 0 ||
        size.height % 2 != 0) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    ID3D11Device& d3d = device->device();
    if (is_device_lost(d3d.GetDeviceRemovedReason())) {
        return common::make_unexpected(VideoIoError::kDeviceLost);
    }
    winrt::com_ptr<ID3D11VideoDevice> video_device;
    winrt::com_ptr<ID3D11VideoContext> video_context;
    // ビデオの機能なしで作ったデバイス（古いドライバー）では、どちらも得られない。
    if (FAILED(d3d.QueryInterface(winrt::guid_of<ID3D11VideoDevice>(), video_device.put_void())) ||
        FAILED(device->context().QueryInterface(winrt::guid_of<ID3D11VideoContext>(),
                                                video_context.put_void()))) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    D3D11_VIDEO_PROCESSOR_CONTENT_DESC content{};
    content.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    content.InputFrameRate = kNominalRate;
    content.InputWidth = size.width;
    content.InputHeight = size.height;
    content.OutputFrameRate = kNominalRate;
    content.OutputWidth = size.width;
    content.OutputHeight = size.height;
    content.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
    winrt::com_ptr<ID3D11VideoProcessorEnumerator> enumerator;
    if (FAILED(video_device->CreateVideoProcessorEnumerator(&content, enumerator.put()))) {
        return common::make_unexpected(is_device_lost(d3d.GetDeviceRemovedReason())
                                           ? VideoIoError::kDeviceLost
                                           : VideoIoError::kUnsupported);
    }
    if (!supports(*enumerator, DXGI_FORMAT_B8G8R8A8_UNORM,
                  D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) ||
        !supports(*enumerator, DXGI_FORMAT_NV12, D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT)) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    winrt::com_ptr<ID3D11VideoProcessor> processor;
    if (FAILED(video_device->CreateVideoProcessor(enumerator.get(), 0, processor.put()))) {
        return common::make_unexpected(is_device_lost(d3d.GetDeviceRemovedReason())
                                           ? VideoIoError::kDeviceLost
                                           : VideoIoError::kUnsupported);
    }
    auto converter = std::make_unique<D3d11Nv12Converter>(
        std::move(device), size, std::move(video_device), std::move(video_context),
        std::move(enumerator), std::move(processor));
    return converter;
}

D3d11Nv12Converter::D3d11Nv12Converter(std::shared_ptr<GpuDevice> device, video::Size size,
                                       winrt::com_ptr<ID3D11VideoDevice> video_device,
                                       winrt::com_ptr<ID3D11VideoContext> video_context,
                                       winrt::com_ptr<ID3D11VideoProcessorEnumerator> enumerator,
                                       winrt::com_ptr<ID3D11VideoProcessor> processor)
    : device_(std::move(device)),
      size_(size),
      video_device_(std::move(video_device)),
      video_context_(std::move(video_context)),
      enumerator_(std::move(enumerator)),
      processor_(std::move(processor)) {
    ID3D11VideoContext& context = *video_context_;
    const auto input = input_color_space();
    const auto output = output_color_space();
    context.VideoProcessorSetStreamColorSpace(processor_.get(), 0, &input);
    context.VideoProcessorSetOutputColorSpace(processor_.get(), &output);
    // Windows 10 のドライバーは DXGI の色空間の指定を優先するので、使えるなら同じ指定をそちらでも
    // 行う（古い指定だけでは、ドライバーによってレンジの変換が行われないことがある）。
    if (const auto context1 = video_context_.try_as<ID3D11VideoContext1>()) {
        context1->VideoProcessorSetStreamColorSpace1(processor_.get(), 0,
                                                     DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
        context1->VideoProcessorSetOutputColorSpace1(processor_.get(),
                                                     DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
    }
    // ドライバーの自動の画質補正（ノイズ除去、輪郭の強調など）を切り、合成の画素をそのまま
    // 色空間だけ変換する。
    context.VideoProcessorSetStreamAutoProcessingMode(processor_.get(), 0, FALSE);
    context.VideoProcessorSetStreamFrameFormat(processor_.get(), 0,
                                               D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
}

common::Result<void, VideoIoError> D3d11Nv12Converter::convert(ID3D11Texture2D& source,
                                                               ID3D11Texture2D& target) {
    ID3D11Device& d3d = device_->device();
    const auto lost_or = [&d3d](VideoIoError otherwise) {
        return is_device_lost(d3d.GetDeviceRemovedReason()) ? VideoIoError::kDeviceLost : otherwise;
    };
    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC input_desc{};
    input_desc.FourCC = 0;
    input_desc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    input_desc.Texture2D.MipSlice = 0;
    input_desc.Texture2D.ArraySlice = 0;
    winrt::com_ptr<ID3D11VideoProcessorInputView> input_view;
    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC output_desc{};
    output_desc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    output_desc.Texture2D.MipSlice = 0;
    winrt::com_ptr<ID3D11VideoProcessorOutputView> output_view;
    // ビューは毎回作る。合成の描画先は使い回しの数枚なので、作り直しの負担は小さく、テクスチャを
    // 持ち続けて描画先の使い回しの判定（参照の数）を狂わせずに済む。
    if (FAILED(video_device_->CreateVideoProcessorInputView(&source, enumerator_.get(), &input_desc,
                                                            input_view.put())) ||
        FAILED(video_device_->CreateVideoProcessorOutputView(&target, enumerator_.get(),
                                                             &output_desc, output_view.put()))) {
        return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
    }
    D3D11_VIDEO_PROCESSOR_STREAM stream{};
    stream.Enable = TRUE;
    stream.pInputSurface = input_view.get();
    const MultithreadLock lock(device_->context());
    if (FAILED(video_context_->VideoProcessorBlt(processor_.get(), output_view.get(), 0, 1,
                                                 &stream))) {
        return common::make_unexpected(lost_or(VideoIoError::kEncodeFailed));
    }
    return {};
}

winrt::com_ptr<ID3D11Texture2D> make_nv12_texture(ID3D11Device& device, video::Size size) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = size.width;
    desc.Height = size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_NV12;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    // ビデオプロセッサーの出力ビューは描画先のテクスチャにしか作れない。
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    winrt::com_ptr<ID3D11Texture2D> texture;
    if (FAILED(device.CreateTexture2D(&desc, nullptr, texture.put()))) {
        return nullptr;
    }
    return texture;
}

}  // namespace vocroz::video_io
