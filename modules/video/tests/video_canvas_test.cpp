// SPDX-License-Identifier: AGPL-3.0-only
//
// キャンバスの選べる組み合わせの単体テスト。

#include "vocroz/video/video_canvas.h"

#include <gtest/gtest.h>

namespace vocroz::video {
namespace {

TEST(VideoCanvasTest, DefaultIsFullHdAt30Fps) {
    const VideoCanvas canvas;
    EXPECT_EQ(canvas_size(canvas), (Size{1920, 1080}));
    EXPECT_EQ(canvas.fps, 30U);
    EXPECT_TRUE(is_supported_canvas(canvas));
}

TEST(VideoCanvasTest, AcceptsOnlyFullHdOrHdAt30Or60Fps) {
    EXPECT_TRUE(is_supported_canvas({1920, 1080, 60}));
    EXPECT_TRUE(is_supported_canvas({1280, 720, 30}));
    EXPECT_TRUE(is_supported_canvas({1280, 720, 60}));
    EXPECT_FALSE(is_supported_canvas({1920, 720, 30}));
    EXPECT_FALSE(is_supported_canvas({3840, 2160, 30}));
    EXPECT_FALSE(is_supported_canvas({1920, 1080, 25}));
    EXPECT_FALSE(is_supported_canvas({0, 0, 0}));
}

}  // namespace
}  // namespace vocroz::video
