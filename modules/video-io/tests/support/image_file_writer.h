// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用: BGRA8 の画素から画像ファイル（PNG、JPEG、BMP、GIF、TIFF）を WIC で書く。
// テストの入力の画像をリポジトリに置かず、テストの中で作るため。
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

#include <wincodec.h>
#include <winrt/base.h>

namespace vocroz::video_io::test {

/// 1 枚の画像（BGRA8、ストレートアルファ、行の間に隙間なし）。
struct Image {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> bgra;
};

/// 全面を 1 色で塗った画像を作る。
inline Image solid_image(std::uint32_t width, std::uint32_t height, std::uint8_t b, std::uint8_t g,
                         std::uint8_t r, std::uint8_t a = 255) {
    Image image{width, height, {}};
    image.bgra.reserve(static_cast<std::size_t>(width) * height * 4);
    for (std::size_t i = 0; i < static_cast<std::size_t>(width) * height; ++i) {
        image.bgra.insert(image.bgra.end(), {b, g, r, a});
    }
    return image;
}

/// 画像を container の形式で書く。GIF は frames を順にフレームとして書く（ほかの形式は先頭だけ）。
/// 失敗したら winrt::hresult_error を投げる。
inline void write_image_file(const std::filesystem::path& file, const GUID& container,
                             const std::vector<Image>& frames) {
    winrt::com_ptr<IWICImagingFactory> factory;
    winrt::check_hresult(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                            winrt::guid_of<IWICImagingFactory>(),
                                            factory.put_void()));
    winrt::com_ptr<IWICStream> stream;
    winrt::check_hresult(factory->CreateStream(stream.put()));
    winrt::check_hresult(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE));
    winrt::com_ptr<IWICBitmapEncoder> encoder;
    winrt::check_hresult(factory->CreateEncoder(container, nullptr, encoder.put()));
    winrt::check_hresult(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache));
    const bool is_gif = container == GUID_ContainerFormatGif;
    for (const Image& image : frames) {
        const UINT stride = image.width * 4;
        winrt::com_ptr<IWICBitmap> bitmap;
        winrt::check_hresult(
            factory->CreateBitmapFromMemory(image.width, image.height, GUID_WICPixelFormat32bppBGRA,
                                            stride, static_cast<UINT>(image.bgra.size()),
                                            const_cast<BYTE*>(image.bgra.data()), bitmap.put()));
        winrt::com_ptr<IWICBitmapFrameEncode> frame;
        winrt::check_hresult(encoder->CreateNewFrame(frame.put(), nullptr));
        winrt::check_hresult(frame->Initialize(nullptr));
        winrt::check_hresult(frame->SetSize(image.width, image.height));
        if (is_gif) {
            // GIF はパレットの画像なので、画素からパレットを作って変換してから書く。
            winrt::com_ptr<IWICPalette> palette;
            winrt::check_hresult(factory->CreatePalette(palette.put()));
            winrt::check_hresult(palette->InitializeFromBitmap(bitmap.get(), 256, FALSE));
            winrt::com_ptr<IWICFormatConverter> converter;
            winrt::check_hresult(factory->CreateFormatConverter(converter.put()));
            winrt::check_hresult(converter->Initialize(bitmap.get(), GUID_WICPixelFormat8bppIndexed,
                                                       WICBitmapDitherTypeNone, palette.get(), 0.0,
                                                       WICBitmapPaletteTypeCustom));
            WICPixelFormatGUID format = GUID_WICPixelFormat8bppIndexed;
            winrt::check_hresult(frame->SetPixelFormat(&format));
            winrt::check_hresult(frame->SetPalette(palette.get()));
            winrt::check_hresult(frame->WriteSource(converter.get(), nullptr));
        } else {
            WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
            winrt::check_hresult(frame->SetPixelFormat(&format));
            winrt::check_hresult(frame->WriteSource(bitmap.get(), nullptr));
        }
        winrt::check_hresult(frame->Commit());
        if (!is_gif) {
            break;
        }
    }
    winrt::check_hresult(encoder->Commit());
}

}  // namespace vocroz::video_io::test
