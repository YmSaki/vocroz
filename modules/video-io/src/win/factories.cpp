// SPDX-License-Identifier: AGPL-3.0-only
//
// factories.h の実装。WinRT の呼び出しは例外（winrt::hresult_error）で失敗を返すので、ここで
// 受け止めてポートのエラーに直し、モジュールの外へ例外を出さない（AGENTS.md 6.2）。

#include "vocroz/video_io/factories.h"

#include <functional>
#include <utility>

#include "win/d3d11_compositor.h"
#include "win/d3d11_gpu_device.h"
#include "win/mf_aac_encoder.h"
#include "win/mf_h264_encoder.h"
#include "win/srt_stream_publisher.h"
#include "win/wgc_capture_support.h"
#include "win/wgc_capture_target_catalog.h"
#include "win/wgc_frame_source.h"
#include "win/wic_preview_encoder.h"
#include "win/wic_still_image_source.h"
#include "win/win32_capture_targets.h"
#include "win/win32_recording_storage.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;
using video::VideoSourceKind;

/// 取り込みの対象と、それがまだあるかを確かめる関数。
struct FoundTarget {
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{nullptr};
    std::function<bool()> exists;
};

// 対象を探して、取り込みの対象を作る。見つからなければ item が nullptr。
FoundTarget find_target(const video::VideoSource& source) {
    switch (source.kind) {
        case VideoSourceKind::kWindow:
            if (const auto window = find_window(source.window_executable, source.window_title)) {
                const HWND handle = *window;
                return {create_capture_item(handle),
                        [handle] { return ::IsWindow(handle) != FALSE; }};
            }
            return {};
        case VideoSourceKind::kDisplay:
            if (const auto monitor = find_display(source.display_device)) {
                // HMONITOR は表示の構成が変わると（解像度の変更でも）無効になりうるので、
                // デバイス名でモニターがまだあるかを確かめる。
                return {create_capture_item(*monitor), [device = source.display_device] {
                            return find_display(device).has_value();
                        }};
            }
            return {};
        case VideoSourceKind::kStillImage:
            return {};
    }
    return {};
}

}  // namespace

common::Result<std::shared_ptr<GpuDevice>, VideoIoError> make_d3d11_gpu_device(GpuDriver driver) {
    try {
        return GpuDevice::create(driver);
    } catch (const winrt::hresult_error&) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
}

std::unique_ptr<video::CaptureTargetCatalog> make_wgc_capture_target_catalog() {
    return std::make_unique<WgcCaptureTargetCatalog>();
}

common::Result<std::unique_ptr<video::FrameSource>, VideoIoError> make_wgc_frame_source(
    std::shared_ptr<GpuDevice> device, const video::VideoSource& source,
    video::FrameSourceListener& listener) {
    if (!device) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    if (!is_capture_supported()) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    try {
        auto target = find_target(source);
        if (!target.item) {
            return common::make_unexpected(VideoIoError::kSourceUnavailable);
        }
        return std::unique_ptr<video::FrameSource>(std::make_unique<WgcFrameSource>(
            std::move(device), std::move(target.item), source.id, source.capture_cursor,
            std::move(target.exists), listener));
    } catch (const winrt::hresult_error& error) {
        // 探した後に対象が消えた、取り込みを許されない窓（管理者の窓など）は、対象がないものと
        // して扱う。ドメインはそのソースを LOST にする。
        return common::make_unexpected(is_device_lost(error.code())
                                           ? VideoIoError::kDeviceLost
                                           : VideoIoError::kSourceUnavailable);
    }
}

common::Result<std::unique_ptr<video::FrameSource>, VideoIoError> make_wic_still_image_source(
    std::shared_ptr<GpuDevice> device, const std::filesystem::path& media_folder,
    std::string_view relative_path) {
    if (!device) {
        return common::make_unexpected(VideoIoError::kUnsupported);
    }
    try {
        auto source = WicStillImageSource::load(*device, media_folder, relative_path);
        if (!source) {
            return common::make_unexpected(source.error());
        }
        return std::unique_ptr<video::FrameSource>(std::move(source).value());
    } catch (const std::exception&) {
        // パスの変換（不正な UTF-8 など）とメモリの確保の失敗。読めないファイルとして扱う。
        return common::make_unexpected(VideoIoError::kSourceUnavailable);
    } catch (const winrt::hresult_error&) {
        return common::make_unexpected(VideoIoError::kSourceUnavailable);
    }
}

common::Result<std::unique_ptr<video::Compositor>, VideoIoError> make_d3d11_compositor(
    std::shared_ptr<GpuDevice> device) {
    try {
        auto compositor = D3d11Compositor::create(std::move(device));
        if (!compositor) {
            return common::make_unexpected(compositor.error());
        }
        return std::unique_ptr<video::Compositor>(std::move(compositor).value());
    } catch (const winrt::hresult_error& error) {
        return common::make_unexpected(is_device_lost(error.code()) ? VideoIoError::kDeviceLost
                                                                    : VideoIoError::kUnsupported);
    }
}

common::Result<std::unique_ptr<video::PreviewEncoder>, VideoIoError> make_wic_preview_encoder(
    std::shared_ptr<GpuDevice> device) {
    try {
        auto encoder = WicPreviewEncoder::create(std::move(device));
        if (!encoder) {
            return common::make_unexpected(encoder.error());
        }
        return std::unique_ptr<video::PreviewEncoder>(std::move(encoder).value());
    } catch (const winrt::hresult_error& error) {
        return common::make_unexpected(is_device_lost(error.code()) ? VideoIoError::kDeviceLost
                                                                    : VideoIoError::kUnsupported);
    }
}

common::Result<std::unique_ptr<video::VideoEncoder>, VideoIoError> make_mf_h264_encoder(
    std::shared_ptr<GpuDevice> device, const video::VideoCanvas& canvas, std::uint32_t bitrate) {
    auto encoder = MfH264Encoder::create(std::move(device), canvas, bitrate);
    if (!encoder) {
        return common::make_unexpected(encoder.error());
    }
    return std::unique_ptr<video::VideoEncoder>(std::move(encoder).value());
}

common::Result<std::unique_ptr<video::AudioEncoder>, VideoIoError> make_mf_aac_encoder(
    std::uint32_t bitrate) {
    auto encoder = MfAacEncoder::create(bitrate);
    if (!encoder) {
        return common::make_unexpected(encoder.error());
    }
    return std::unique_ptr<video::AudioEncoder>(std::move(encoder).value());
}

std::unique_ptr<video::RecordingStorage> make_win32_recording_storage() {
    return std::make_unique<Win32RecordingStorage>();
}

std::unique_ptr<video::StreamPublisherFactory> make_srt_stream_publisher_factory(
    common::Logger& logger) {
    return std::make_unique<SrtStreamPublisherFactory>(logger);
}

}  // namespace vocroz::video_io
