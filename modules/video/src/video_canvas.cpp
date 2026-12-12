// SPDX-License-Identifier: AGPL-3.0-only
//
// video_canvas.h の実装。

#include "vocroz/video/video_canvas.h"

namespace vocroz::video {
namespace {

// 選べる大きさ。1080p はハードウェアのエンコーダー向けの既定、720p はソフトウェアのエンコーダーの
// ときに CPU の負荷を抑えるための大きさ（docs/adr/0046-video-architecture.md）。
constexpr Size kFullHd{1920, 1080};
constexpr Size kHd{1280, 720};

// 選べるフレームレート。
constexpr std::uint32_t kStandardFps = 30;
constexpr std::uint32_t kHighFps = 60;

}  // namespace

bool is_supported_canvas(const VideoCanvas& canvas) noexcept {
    const Size size = canvas_size(canvas);
    return (size == kFullHd || size == kHd) &&
           (canvas.fps == kStandardFps || canvas.fps == kHighFps);
}

}  // namespace vocroz::video
