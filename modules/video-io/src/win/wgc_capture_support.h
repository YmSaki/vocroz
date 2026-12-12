// SPDX-License-Identifier: AGPL-3.0-only
//
// Windows Graphics Capture を使えるかの判定と、取り込みの対象（GraphicsCaptureItem）の作成。
// 一覧（UNSUPPORTED の判定）と取り込みの両方が使う。
#pragma once

#include <windows.h>
#include <winrt/Windows.Graphics.Capture.h>

namespace vocroz::video_io {

/// この OS で Windows Graphics Capture を使えるか。Windows 10 1903 以降で、
/// GraphicsCaptureSession::IsSupported() が true のとき。
/// スレッド安全性: COM を初期化したどのスレッドからも呼べる。
[[nodiscard]] bool is_capture_supported() noexcept;

/// ウィンドウの取り込みの対象を作る。
/// @throw winrt::hresult_error 作れなかった（ウィンドウが消えたなど）
[[nodiscard]] winrt::Windows::Graphics::Capture::GraphicsCaptureItem create_capture_item(
    HWND window);

/// モニターの取り込みの対象を作る。
/// @throw winrt::hresult_error 作れなかった（モニターが外れたなど）
[[nodiscard]] winrt::Windows::Graphics::Capture::GraphicsCaptureItem create_capture_item(
    HMONITOR monitor);

}  // namespace vocroz::video_io
