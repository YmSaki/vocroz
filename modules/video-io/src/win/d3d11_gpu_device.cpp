// SPDX-License-Identifier: AGPL-3.0-only
//
// d3d11_gpu_device.h の実装。

#include "win/d3d11_gpu_device.h"

#include <array>
#include <utility>

#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include "video_io_constants.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

/// 受け付ける機能レベル。10_0 まで下げるのは、古い GPU と WARP でも静止画とキャプチャを扱える
/// ようにするため（テクスチャの辺の上限 8192 は 10_0 でも満たす）。
constexpr std::array<D3D_FEATURE_LEVEL, 4> kFeatureLevels{
    D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};

// 高性能の優先でアダプターを選ぶ。IDXGIFactory6 がない OS（Windows 10 1803 より前）では
// nullptr を返し、D3D11 の既定のアダプターを使う。
winrt::com_ptr<IDXGIAdapter1> pick_high_performance_adapter() {
    winrt::com_ptr<IDXGIFactory6> factory;
    if (FAILED(::CreateDXGIFactory1(winrt::guid_of<IDXGIFactory6>(), factory.put_void()))) {
        return nullptr;
    }
    winrt::com_ptr<IDXGIAdapter1> adapter;
    if (FAILED(factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                   winrt::guid_of<IDXGIAdapter1>(),
                                                   adapter.put_void()))) {
        return nullptr;
    }
    return adapter;
}

HRESULT create_device(GpuDriver driver, UINT flags, winrt::com_ptr<ID3D11Device>& device,
                      winrt::com_ptr<ID3D11DeviceContext>& context) {
    winrt::com_ptr<IDXGIAdapter1> adapter;
    D3D_DRIVER_TYPE type = D3D_DRIVER_TYPE_WARP;
    switch (driver) {
        case GpuDriver::kHardware:
            adapter = pick_high_performance_adapter();
            // アダプターを指定するときは D3D_DRIVER_TYPE_UNKNOWN にする決まり。
            type = adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;
            break;
        case GpuDriver::kWarp:
            type = D3D_DRIVER_TYPE_WARP;
            break;
    }
    return ::D3D11CreateDevice(adapter.get(), type, nullptr, flags, kFeatureLevels.data(),
                               static_cast<UINT>(kFeatureLevels.size()), D3D11_SDK_VERSION,
                               device.put(), nullptr, context.put());
}

}  // namespace

common::Result<std::shared_ptr<GpuDevice>, VideoIoError> GpuDevice::create(GpuDriver driver) {
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    // BGRA: Windows Graphics Capture と WIC の画素形式。VIDEO: NV12
    // への変換（ビデオプロセッサー）。
    // ビデオの機能を持たないデバイス（古いドライバー）でもキャプチャはできるので、作れなければ
    // ビデオの機能なしで作り直す。
    HRESULT result =
        create_device(driver, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                      device, context);
    if (FAILED(result)) {
        device = nullptr;
        context = nullptr;
        result = create_device(driver, D3D11_CREATE_DEVICE_BGRA_SUPPORT, device, context);
    }
    if (FAILED(result)) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    // キャプチャの到着（スレッドプール）と合成とエンコードが同じデバイスを使うので、
    // イミディエイトコンテキストの呼び出しを D3D11 に直列にさせる。
    if (const auto multithread = device.try_as<ID3D11Multithread>()) {
        multithread->SetMultithreadProtected(TRUE);
    }
    const auto dxgi_device = device.try_as<IDXGIDevice>();
    if (!dxgi_device) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    if (driver == GpuDriver::kHardware) {
        // 映像の GPU の仕事を、ほかのプロセスの GPU の仕事より後にする。映像は音声より優先度が
        // 低い（フレームを捨ててよい）ため。失敗しても（権限や古いドライバー）映像は動くので無視する。
        (void)dxgi_device->SetGPUThreadPriority(kGpuThreadPriority);
    }
    winrt::com_ptr<::IInspectable> inspectable;
    if (FAILED(::CreateDirect3D11DeviceFromDXGIDevice(dxgi_device.get(), inspectable.put()))) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    auto winrt_device =
        inspectable.as<winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();
    return std::make_shared<GpuDevice>(std::move(device), std::move(context),
                                       std::move(winrt_device));
}

GpuDevice::GpuDevice(winrt::com_ptr<ID3D11Device> device,
                     winrt::com_ptr<ID3D11DeviceContext> context,
                     winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice winrt_device)
    : device_(std::move(device)),
      context_(std::move(context)),
      winrt_device_(std::move(winrt_device)) {}

bool is_device_lost(HRESULT result) noexcept {
    return result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
           result == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

}  // namespace vocroz::video_io
