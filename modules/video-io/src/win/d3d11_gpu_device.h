// SPDX-License-Identifier: AGPL-3.0-only
//
// キャプチャ、合成、エンコードが共有する Direct3D 11 のデバイス（factories.h の GpuDevice
// の中身）。 docs/adr/0046-video-architecture.md の「GPU 合成」のとおり、本番は DXGI
// の高性能の優先で選んだ アダプター、テストは WARP で作る。
#pragma once

#include <d3d11.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include "vocroz/common/result.h"
#include "vocroz/video/video_io_error.h"
#include "vocroz/video_io/factories.h"

namespace vocroz::video_io {

/// Direct3D 11 のデバイスと、Windows Graphics Capture に渡す WinRT のデバイス。
/// スレッド安全性: マルチスレッドの保護を有効にしてあるので、どのスレッドからも使える。
/// イミディエイトコンテキストの呼び出しは D3D11 がデバイスの中で直列にする。
class GpuDevice {
public:
    /// デバイスを作る。
    /// @return デバイス。作れなければ kUnsupported
    [[nodiscard]] static common::Result<std::shared_ptr<GpuDevice>, video::VideoIoError> create(
        GpuDriver driver);

    GpuDevice(winrt::com_ptr<ID3D11Device> device, winrt::com_ptr<ID3D11DeviceContext> context,
              winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrt_device);

    /// D3D11 のデバイス。
    [[nodiscard]] ID3D11Device& device() const noexcept {
        return *device_;
    }

    /// D3D11 のイミディエイトコンテキスト。
    [[nodiscard]] ID3D11DeviceContext& context() const noexcept {
        return *context_;
    }

    /// Windows Graphics Capture のフレームプールに渡すデバイス。
    [[nodiscard]] const winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice&
    winrt_device() const noexcept {
        return winrt_device_;
    }

private:
    winrt::com_ptr<ID3D11Device> device_;
    winrt::com_ptr<ID3D11DeviceContext> context_;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrt_device_;
};

/// HRESULT がデバイスの喪失（取り外し、リセット、ドライバーの異常）を表すか。
[[nodiscard]] bool is_device_lost(HRESULT result) noexcept;

}  // namespace vocroz::video_io
