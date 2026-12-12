// SPDX-License-Identifier: AGPL-3.0-only
//
// video の FrameSource の WIC による静止画の実装（docs/adr/0046-video-architecture.md の
// 「キャプチャ」）。メディアフォルダの中のファイルを 1 回だけ読み、変更しないテクスチャにする。
#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

#include "vocroz/common/result.h"
#include "vocroz/video/ports/frame_source.h"
#include "vocroz/video/video_io_error.h"

#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io {

/// 読み込んだ静止画 1 枚。
/// スレッド安全性: 作った後は変更しないので、latest_frame() はどのスレッドからも呼べる。
class WicStillImageSource final : public video::FrameSource {
public:
    /// メディアフォルダの中の静止画を読み込む。
    /// @return ソース。失敗の理由は factories.h の make_wic_still_image_source() を参照
    [[nodiscard]] static common::Result<std::unique_ptr<WicStillImageSource>, video::VideoIoError>
    load(GpuDevice& device, const std::filesystem::path& media_folder,
         std::string_view relative_path);

    explicit WicStillImageSource(video::FrameRef frame) : frame_(std::move(frame)) {}

    [[nodiscard]] std::optional<video::FrameRef> latest_frame() override {
        return frame_;
    }

private:
    const video::FrameRef frame_;
};

/// メディアフォルダからの相対パス（区切りは "/"、UTF-8）を、フォルダの中のファイルのパスにする。
/// 絶対パス、ドライブ名、"\"、"."、".." の要素、対応しない拡張子は受け付けない。
/// リンクやジャンクションをたどった先がフォルダの外なら受け付けない。
/// @return ファイルのパス。受け付けなければ std::nullopt
[[nodiscard]] std::optional<std::filesystem::path> resolve_still_image_path(
    const std::filesystem::path& media_folder, std::string_view relative_path);

}  // namespace vocroz::video_io
