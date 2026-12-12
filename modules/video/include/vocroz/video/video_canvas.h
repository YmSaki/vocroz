// SPDX-License-Identifier: AGPL-3.0-only
//
// 合成の大きさとフレームレート（キャンバス）。
// 選べるのは 1920×1080 と 1280×720、30 fps と 60 fps の組み合わせだけにする。エンコーダーの
// ビットレートの既定値と、GPU とエンコーダーの負荷の見積もりを、この組み合わせで決めているため
// （docs/adr/0046-video-architecture.md）。
#pragma once

#include <cstdint>

#include "vocroz/video/geometry.h"

namespace vocroz::video {

/// キャンバス。既定は 1920×1080、30 fps。
struct VideoCanvas {
    std::uint32_t width = 1920;
    std::uint32_t height = 1080;
    std::uint32_t fps = 30;

    friend bool operator==(const VideoCanvas&, const VideoCanvas&) = default;
};

/// 選べる組み合わせなら true。
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] bool is_supported_canvas(const VideoCanvas& canvas) noexcept;

/// キャンバスの画素の大きさ。
[[nodiscard]] constexpr Size canvas_size(const VideoCanvas& canvas) noexcept {
    return Size{canvas.width, canvas.height};
}

}  // namespace vocroz::video
