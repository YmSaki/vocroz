// SPDX-License-Identifier: AGPL-3.0-only
//
// Direct3D 11 による合成のテスト。WARP（ソフトウェア描画）のデバイスで合成し、合成したテクスチャの
// 画素を読み出して、位置、大きさ、クロップ、不透明度、Z-order のとおりに描けたかを確かめる。
// GPU のない Windows の CI でも動く。

#include <array>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <optional>
#include <vector>

#include <gtest/gtest.h>
#include <winrt/base.h>

#include "vocroz/video/composition_plan.h"
#include "vocroz/video/ports/compositor.h"
#include "vocroz/video_io/factories.h"

#include "support/texture_reader.h"
#include "support/texture_writer.h"
#include "win/d3d11_frame_handle.h"
#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io {
namespace {

using test::Bgra;
using test::make_solid_frame;
using test::make_striped_texture;
using test::TextureUse;
using video::ComposeItem;
using video::FrameRef;
using video::Rect;
using video::Size;
using video::VideoCanvas;
using video::VideoIoError;

constexpr Bgra kRed{0, 0, 255, 255};
constexpr Bgra kGreen{0, 255, 0, 255};
constexpr Bgra kBlue{255, 0, 0, 255};
constexpr Bgra kOpaqueBlack{0, 0, 0, 255};

// 試験のキャンバス。小さくして WARP の描画と読み出しを速くする。
constexpr VideoCanvas kCanvas{16, 16, 30};

// 線形補間と 8 bit の丸めの誤差（1 段）を許す。
constexpr int kTolerance = 2;

::testing::AssertionResult near_color(const std::array<std::uint8_t, 4>& actual, Bgra expected) {
    for (std::size_t i = 0; i < 4; ++i) {
        if (std::abs(static_cast<int>(actual[i]) - static_cast<int>(expected[i])) > kTolerance) {
            return ::testing::AssertionFailure()
                   << "BGRA (" << +actual[0] << ", " << +actual[1] << ", " << +actual[2] << ", "
                   << +actual[3] << ") != (" << +expected[0] << ", " << +expected[1] << ", "
                   << +expected[2] << ", " << +expected[3] << ")";
        }
    }
    return ::testing::AssertionSuccess();
}

Rect whole(Size size) {
    return Rect{0.0, 0.0, static_cast<double>(size.width), static_cast<double>(size.height)};
}

class D3d11CompositorTest : public ::testing::Test {
protected:
    void SetUp() override {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        auto device = make_d3d11_gpu_device(GpuDriver::kWarp);
        ASSERT_TRUE(device);
        device_ = device.value();
        auto compositor = make_d3d11_compositor(device_);
        ASSERT_TRUE(compositor);
        compositor_ = std::move(compositor).value();
    }

    std::optional<test::Pixels> compose(const std::vector<ComposeItem>& items,
                                        VideoCanvas canvas = kCanvas) {
        auto frame = compositor_->compose(canvas, items);
        if (!frame) {
            ADD_FAILURE() << "compose failed";
            return std::nullopt;
        }
        EXPECT_EQ(frame.value().size, video::canvas_size(canvas));
        const auto& handle = dynamic_cast<const D3d11FrameHandle&>(*frame.value().handle);
        return test::read_pixels(*device_, handle.texture());
    }

    std::shared_ptr<GpuDevice> device_;
    std::unique_ptr<video::Compositor> compositor_;
};

TEST_F(D3d11CompositorTest, EmptySceneIsOpaqueBlack) {
    const auto pixels = compose({});
    ASSERT_TRUE(pixels);
    EXPECT_TRUE(near_color(pixels->at(0, 0), kOpaqueBlack));
    EXPECT_TRUE(near_color(pixels->at(15, 15), kOpaqueBlack));
}

TEST_F(D3d11CompositorTest, DrawsLayerAtPositionAndSize) {
    // 4×4 の赤を、キャンバスの (4, 4) から 8×8 に拡大して描く。外側は黒のまま。
    const auto red = make_solid_frame(*device_, {4, 4}, kRed);
    const auto pixels = compose({ComposeItem{red, whole(red.size), Rect{4.0, 4.0, 8.0, 8.0}, 1.0}});
    ASSERT_TRUE(pixels);
    EXPECT_TRUE(near_color(pixels->at(4, 4), kRed));
    EXPECT_TRUE(near_color(pixels->at(11, 11), kRed));
    EXPECT_TRUE(near_color(pixels->at(3, 3), kOpaqueBlack));
    EXPECT_TRUE(near_color(pixels->at(12, 12), kOpaqueBlack));
    EXPECT_TRUE(near_color(pixels->at(12, 4), kOpaqueBlack));
}

TEST_F(D3d11CompositorTest, CropsSourceRectangle) {
    // 左半分が赤、右半分が緑のフレームの右半分だけを、キャンバス全体に描く。
    const Size size{32, 16};
    const FrameRef frame{std::make_shared<D3d11FrameHandle>(make_striped_texture(
                             *device_, size, {kRed, kGreen}, TextureUse::kShaderReadable)),
                         size, 0};
    const auto pixels =
        compose({ComposeItem{frame, Rect{16.0, 0.0, 16.0, 16.0}, whole({16, 16}), 1.0}});
    ASSERT_TRUE(pixels);
    for (std::uint32_t x = 0; x < 16; ++x) {
        EXPECT_TRUE(near_color(pixels->at(x, 8), kGreen)) << "x=" << x;
    }
}

TEST_F(D3d11CompositorTest, BlendsByOpacityOverLowerLayers) {
    // 不透明度 0.5 の赤を青の上に重ねると、赤と青が半分ずつになり、アルファは不透明のまま。
    const auto blue = make_solid_frame(*device_, {4, 4}, kBlue);
    const auto red = make_solid_frame(*device_, {4, 4}, kRed);
    const auto pixels = compose({ComposeItem{blue, whole(blue.size), whole({16, 16}), 1.0},
                                 ComposeItem{red, whole(red.size), whole({16, 16}), 0.5}});
    ASSERT_TRUE(pixels);
    EXPECT_TRUE(near_color(pixels->at(8, 8), Bgra{128, 0, 128, 255}));
}

TEST_F(D3d11CompositorTest, LaterItemsAreDrawnInFront) {
    // 赤を全面に、緑を左半分に描く。Z-order の手前（後の項目）が見える。
    const auto red = make_solid_frame(*device_, {4, 4}, kRed);
    const auto green = make_solid_frame(*device_, {4, 4}, kGreen);
    const ComposeItem red_item{red, whole(red.size), whole({16, 16}), 1.0};
    const ComposeItem green_item{green, whole(green.size), Rect{0.0, 0.0, 8.0, 16.0}, 1.0};

    const auto green_front = compose({red_item, green_item});
    ASSERT_TRUE(green_front);
    EXPECT_TRUE(near_color(green_front->at(2, 8), kGreen));
    EXPECT_TRUE(near_color(green_front->at(13, 8), kRed));

    const auto red_front = compose({green_item, red_item});
    ASSERT_TRUE(red_front);
    EXPECT_TRUE(near_color(red_front->at(2, 8), kRed));
    EXPECT_TRUE(near_color(red_front->at(13, 8), kRed));
}

TEST_F(D3d11CompositorTest, LostSourcesLeaveTheirLayerTransparent) {
    // ドメインの合成の計画は、フレームのない（LOST の）レイヤーを描く項目から外す。下のレイヤーが
    // そのまま見え、喪失したソースの古いフレームや色は残らない。
    const auto red = make_solid_frame(*device_, {4, 4}, kRed);
    video::VideoScene scene;
    scene.id = "scene-1";
    scene.layers = {
        video::VideoLayer{"layer-1", "source-1", video::LayerGeometry{}},
        video::VideoLayer{"layer-2", "source-2",
                          video::LayerGeometry{Rect{0.0, 0.0, 0.5, 1.0}, {}, 1.0}},
    };
    // source-2 は LOST なので、描けるソースの一覧にない。
    const std::vector<video::SourceFrameInfo> frames{video::SourceFrameInfo{"source-1", red.size}};
    const auto plan = video::plan_composition(scene, kCanvas, frames);
    ASSERT_EQ(plan.size(), 1U);
    std::vector<ComposeItem> items;
    for (const auto& placement : plan) {
        items.push_back(
            ComposeItem{red, placement.source_rect, placement.dest_rect, placement.opacity});
    }
    const auto pixels = compose(items);
    ASSERT_TRUE(pixels);
    EXPECT_TRUE(near_color(pixels->at(2, 8), kRed));
    EXPECT_TRUE(near_color(pixels->at(13, 8), kRed));
}

TEST_F(D3d11CompositorTest, CopiesFramesThatShadersCannotRead) {
    // Windows Graphics Capture のフレームはシェーダーから読めないことがあるので、写してから描く。
    const auto green = make_solid_frame(*device_, {4, 4}, kGreen, TextureUse::kCopyOnly);
    const auto pixels = compose({ComposeItem{green, whole(green.size), whole({16, 16}), 1.0}});
    ASSERT_TRUE(pixels);
    EXPECT_TRUE(near_color(pixels->at(8, 8), kGreen));
}

TEST_F(D3d11CompositorTest, ReusesTargetsAndDropsWhenAllAreHeld) {
    // エンコーダーの待ち行列とプレビューが持っている描画先には描かない。すべて使われていれば、
    // テクスチャを増やさずにその周期の合成をやめる。
    std::vector<FrameRef> held;
    for (int i = 0; i < 4; ++i) {
        auto frame = compositor_->compose(kCanvas, {});
        ASSERT_TRUE(frame) << i;
        for (const auto& previous : held) {
            EXPECT_NE(previous.handle, frame.value().handle);
        }
        held.push_back(frame.value());
    }
    const auto dropped = compositor_->compose(kCanvas, {});
    ASSERT_FALSE(dropped);
    EXPECT_EQ(dropped.error(), VideoIoError::kEncodeFailed);

    // 参照を持ち続けないよう、アドレスだけを覚えておく。
    const video::FrameHandle* const released = held.front().handle.get();
    held.erase(held.begin());
    auto reused = compositor_->compose(kCanvas, {});
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused.value().handle.get(), released);
}

TEST_F(D3d11CompositorTest, FollowsCanvasSizeChanges) {
    const VideoCanvas narrow{8, 4, 30};
    const auto pixels = compose({}, narrow);
    ASSERT_TRUE(pixels);
    EXPECT_EQ(pixels->width, 8U);
    EXPECT_EQ(pixels->height, 4U);
}

}  // namespace
}  // namespace vocroz::video_io
