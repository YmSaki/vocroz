// SPDX-License-Identifier: AGPL-3.0-only
//
// wgc_capture_support.h の実装。

#include "win/wgc_capture_support.h"

#include <windows.graphics.capture.interop.h>
#include <winrt/Windows.Foundation.Metadata.h>

#include "video_io_constants.h"

namespace vocroz::video_io {
namespace {

namespace capture = winrt::Windows::Graphics::Capture;

}  // namespace

bool is_capture_supported() noexcept {
    try {
        // 1903 より古い OS には IsSupported() 自体がないので、先に API の版を確かめる。
        using winrt::Windows::Foundation::Metadata::ApiInformation;
        if (!ApiInformation::IsApiContractPresent(L"Windows.Foundation.UniversalApiContract",
                                                  kCaptureApiContractVersion)) {
            return false;
        }
        return capture::GraphicsCaptureSession::IsSupported();
    } catch (...) {
        // WinRT を使えない（COM が初期化されていないなど）なら、使えないものとして扱う。
        return false;
    }
}

capture::GraphicsCaptureItem create_capture_item(HWND window) {
    const auto interop =
        winrt::get_activation_factory<capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    capture::GraphicsCaptureItem item{nullptr};
    winrt::check_hresult(interop->CreateForWindow(
        window, winrt::guid_of<capture::GraphicsCaptureItem>(), winrt::put_abi(item)));
    return item;
}

capture::GraphicsCaptureItem create_capture_item(HMONITOR monitor) {
    const auto interop =
        winrt::get_activation_factory<capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    capture::GraphicsCaptureItem item{nullptr};
    winrt::check_hresult(interop->CreateForMonitor(
        monitor, winrt::guid_of<capture::GraphicsCaptureItem>(), winrt::put_abi(item)));
    return item;
}

}  // namespace vocroz::video_io
