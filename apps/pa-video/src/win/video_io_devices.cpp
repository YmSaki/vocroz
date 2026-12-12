// SPDX-License-Identifier: AGPL-3.0-only
//
// video_io_devices.h の実装。

#include "win/video_io_devices.h"

#include <filesystem>
#include <utility>

namespace vocroz::pa_video::win {

using video::VideoIoError;

common::Result<std::unique_ptr<video::FrameSource>, VideoIoError> VideoIoDevices::create(
    const video::VideoSource& source, const std::string& media_folder,
    video::FrameSourceListener& listener) {
    const auto device = this->device();
    if (!device) {
        // 合成の部品を作れていない（GPU のデバイスがない）。デバイスを作り直した後で取り込み直す。
        return common::make_unexpected(VideoIoError::kDeviceLost);
    }
    switch (source.kind) {
        case video::VideoSourceKind::kStillImage: {
            if (media_folder.empty()) {
                return common::make_unexpected(VideoIoError::kSourceUnavailable);
            }
            const std::filesystem::path folder{
                std::u8string(media_folder.begin(), media_folder.end())};
            return video_io::make_wic_still_image_source(device, folder, source.still_image_path);
        }
        case video::VideoSourceKind::kWindow:
        case video::VideoSourceKind::kDisplay:
            return video_io::make_wgc_frame_source(device, source, listener);
    }
    return common::make_unexpected(VideoIoError::kUnsupported);
}

std::optional<video::VideoPipeline::Renderer> VideoIoDevices::create_renderer() {
    // 失われたデバイスの上の部品は使えないので、デバイスごと作り直す。
    {
        const std::lock_guard lock(device_mutex_);
        device_.reset();
    }
    auto device = video_io::make_d3d11_gpu_device(video_io::GpuDriver::kHardware);
    if (!device) {
        return std::nullopt;
    }
    auto compositor = video_io::make_d3d11_compositor(device.value());
    auto preview = video_io::make_wic_preview_encoder(device.value());
    if (!compositor || !preview) {
        return std::nullopt;
    }
    {
        const std::lock_guard lock(device_mutex_);
        device_ = std::move(device).value();
    }
    return video::VideoPipeline::Renderer{
        std::shared_ptr<video::Compositor>(std::move(compositor).value()),
        std::shared_ptr<video::PreviewEncoder>(std::move(preview).value())};
}

common::Result<std::unique_ptr<video::VideoEncoder>, VideoIoError>
VideoIoDevices::create_video_encoder(const video::VideoCanvas& canvas, std::uint32_t bitrate) {
    const auto device = this->device();
    if (!device) {
        // 合成の部品を作り直している途中。録画の開始を失敗として知らせる。
        return common::make_unexpected(VideoIoError::kDeviceLost);
    }
    return video_io::make_mf_h264_encoder(device, canvas, bitrate);
}

common::Result<std::unique_ptr<video::AudioEncoder>, VideoIoError>
VideoIoDevices::create_audio_encoder(std::uint32_t bitrate) {
    return video_io::make_mf_aac_encoder(bitrate);
}

std::shared_ptr<video_io::GpuDevice> VideoIoDevices::device() const {
    const std::lock_guard lock(device_mutex_);
    return device_;
}

}  // namespace vocroz::pa_video::win
