// SPDX-License-Identifier: AGPL-3.0-only
//
// wic_still_image_source.h の実装。

#include "win/wic_still_image_source.h"

#include <algorithm>
#include <array>
#include <string>
#include <system_error>
#include <vector>

#include <wincodec.h>
#include <winrt/base.h>

#include "video_io_constants.h"
#include "win/d3d11_frame_handle.h"

namespace vocroz::video_io {
namespace {

namespace fs = std::filesystem;
using video::VideoIoError;

/// 受け付ける WIC のコンテナ形式。拡張子を偽ったファイル（TIFF や ICO など）を開かないため、
/// デコーダーが判定した形式でも確かめる。
const std::array<GUID, 4> kAllowedContainers{GUID_ContainerFormatPng, GUID_ContainerFormatJpeg,
                                             GUID_ContainerFormatBmp, GUID_ContainerFormatGif};

std::string to_lower_ascii(std::string text) {
    std::ranges::transform(text, text.begin(), [](char c) {
        return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    });
    return text;
}

bool has_allowed_extension(std::string_view relative_path) {
    const std::size_t dot = relative_path.rfind('.');
    if (dot == std::string_view::npos) {
        return false;
    }
    const std::string extension = to_lower_ascii(std::string(relative_path.substr(dot)));
    return std::ranges::find(kStillImageExtensions, extension) != kStillImageExtensions.end();
}

// 区切りが "/" だけで、どの要素も空、"."、".." でない相対パスか。
bool is_plain_relative_path(std::string_view path) {
    if (path.empty() || path.front() == '/' || path.find('\\') != std::string_view::npos ||
        path.find(':') != std::string_view::npos || path.find('\0') != std::string_view::npos) {
        return false;
    }
    std::size_t begin = 0;
    while (begin <= path.size()) {
        const std::size_t end = std::min(path.find('/', begin), path.size());
        const std::string_view element = path.substr(begin, end - begin);
        if (element.empty() || element == "." || element == "..") {
            return false;
        }
        begin = end + 1;
    }
    return true;
}

// 失敗した HRESULT を、ポートのエラーに直す。
VideoIoError to_error(HRESULT result) {
    return is_device_lost(result) ? VideoIoError::kDeviceLost : VideoIoError::kSourceUnavailable;
}

struct DecodedImage {
    video::Size size;
    std::vector<std::uint8_t> pixels;  // 乗算済みアルファの BGRA8、行の間に隙間なし
};

common::Result<DecodedImage, VideoIoError> decode(const fs::path& file) {
    winrt::com_ptr<IWICImagingFactory> factory;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  winrt::guid_of<IWICImagingFactory>(), factory.put_void()))) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, decoder.put()))) {
        return common::make_unexpected(VideoIoError::kSourceUnavailable);
    }
    GUID container{};
    if (FAILED(decoder->GetContainerFormat(&container)) ||
        std::ranges::find(kAllowedContainers, container) == kAllowedContainers.end()) {
        return common::make_unexpected(VideoIoError::kSourceUnavailable);
    }
    // GIF は最初のフレームだけを使う（動きのある GIF も 1 枚の静止画として扱う）。
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    UINT width = 0;
    UINT height = 0;
    if (FAILED(decoder->GetFrame(0, frame.put())) || FAILED(frame->GetSize(&width, &height))) {
        return common::make_unexpected(VideoIoError::kSourceUnavailable);
    }
    if (width == 0 || height == 0 || width > kMaxStillImageEdge || height > kMaxStillImageEdge) {
        return common::make_unexpected(VideoIoError::kSourceUnavailable);
    }
    // 合成は BGRA8
    // のテクスチャを重ねるので、透明の部分を正しく重ねられる乗算済みアルファにそろえる。
    winrt::com_ptr<IWICBitmapSource> converted;
    if (FAILED(::WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, frame.get(),
                                        converted.put()))) {
        return common::make_unexpected(VideoIoError::kSourceUnavailable);
    }
    const UINT stride = width * 4;
    DecodedImage image{video::Size{width, height},
                       std::vector<std::uint8_t>(static_cast<std::size_t>(stride) * height)};
    if (FAILED(converted->CopyPixels(nullptr, stride, static_cast<UINT>(image.pixels.size()),
                                     image.pixels.data()))) {
        return common::make_unexpected(VideoIoError::kSourceUnavailable);
    }
    return image;
}

}  // namespace

std::optional<fs::path> resolve_still_image_path(const fs::path& media_folder,
                                                 std::string_view relative_path) {
    if (!is_plain_relative_path(relative_path) || !has_allowed_extension(relative_path)) {
        return std::nullopt;
    }
    const std::u8string utf8(relative_path.begin(), relative_path.end());
    std::error_code error;
    const fs::path root = fs::canonical(media_folder, error);
    if (error) {
        return std::nullopt;
    }
    // リンクとジャンクションをたどった後の実体の場所で、メディアフォルダの中かを確かめる。
    const fs::path file = fs::canonical(root / fs::path(utf8), error);
    if (error) {
        return std::nullopt;
    }
    const fs::path inside = file.lexically_relative(root);
    if (inside.empty() || inside.is_absolute() || *inside.begin() == "..") {
        return std::nullopt;
    }
    if (!fs::is_regular_file(file, error) || error) {
        return std::nullopt;
    }
    return file;
}

common::Result<std::unique_ptr<WicStillImageSource>, VideoIoError> WicStillImageSource::load(
    GpuDevice& device, const fs::path& media_folder, std::string_view relative_path) {
    const auto file = resolve_still_image_path(media_folder, relative_path);
    if (!file) {
        return common::make_unexpected(VideoIoError::kSourceUnavailable);
    }
    auto image = decode(*file);
    if (!image) {
        return common::make_unexpected(image.error());
    }
    const DecodedImage& decoded = image.value();
    // 静止画は変わらないので、変更しないテクスチャ（IMMUTABLE）にして GPU に置いたままにする。
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = decoded.size.width;
    desc.Height = decoded.size.height;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{decoded.pixels.data(), decoded.size.width * 4, 0};
    winrt::com_ptr<ID3D11Texture2D> texture;
    if (const HRESULT result = device.device().CreateTexture2D(&desc, &data, texture.put());
        FAILED(result)) {
        return common::make_unexpected(to_error(result));
    }
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    return std::make_unique<WicStillImageSource>(video::FrameRef{
        std::make_shared<const D3d11FrameHandle>(std::move(texture)), decoded.size, now.QuadPart});
}

}  // namespace vocroz::video_io
