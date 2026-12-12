// SPDX-License-Identifier: AGPL-3.0-only
//
// 合成の幾何計算（plan_composition）の単体テスト。

#include "vocroz/video/composition_plan.h"

#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace vocroz::video {
namespace {

VideoLayer layer(std::string id, std::string source_id, Rect rect, CropInsets crop = {},
                 double opacity = 1.0) {
    VideoLayer l;
    l.id = std::move(id);
    l.source_id = std::move(source_id);
    l.geometry = LayerGeometry{rect, crop, opacity};
    return l;
}

VideoScene scene_of(std::vector<VideoLayer> layers) {
    VideoScene s;
    s.id = "scene-1";
    s.layers = std::move(layers);
    return s;
}

// 割り算の丸めの誤差を許して矩形を比べる。
void expect_rect(const Rect& actual, const Rect& expected) {
    constexpr double kTolerance = 1e-9;
    EXPECT_NEAR(actual.x, expected.x, kTolerance);
    EXPECT_NEAR(actual.y, expected.y, kTolerance);
    EXPECT_NEAR(actual.width, expected.width, kTolerance);
    EXPECT_NEAR(actual.height, expected.height, kTolerance);
}

const VideoCanvas kCanvas{1920, 1080, 30};
const std::vector<SourceFrameInfo> kFrames{{"src-a", {1280, 720}}, {"src-b", {800, 600}}};

TEST(CompositionPlanTest, FullCanvasLayerReadsWholeFrame) {
    const auto plan =
        plan_composition(scene_of({layer("layer-1", "src-a", {0, 0, 1, 1})}), kCanvas, kFrames);
    ASSERT_EQ(plan.size(), 1U);
    EXPECT_EQ(plan[0].layer_id, "layer-1");
    expect_rect(plan[0].source_rect, Rect{0, 0, 1280, 720});
    expect_rect(plan[0].dest_rect, Rect{0, 0, 1920, 1080});
    EXPECT_DOUBLE_EQ(plan[0].opacity, 1.0);
}

TEST(CompositionPlanTest, PositionAndSizeAreRelativeToCanvas) {
    const auto plan = plan_composition(
        scene_of({layer("layer-1", "src-b", {0.75, 0.5, 0.25, 0.25})}), kCanvas, kFrames);
    ASSERT_EQ(plan.size(), 1U);
    expect_rect(plan[0].dest_rect, Rect{1440, 540, 480, 270});
    expect_rect(plan[0].source_rect, Rect{0, 0, 800, 600});
}

TEST(CompositionPlanTest, CropSelectsPartOfTheFrame) {
    const auto plan = plan_composition(
        scene_of({layer("layer-1", "src-a", {0, 0, 1, 1}, CropInsets{0.25, 0.5, 0.25, 0.0})}),
        kCanvas, kFrames);
    ASSERT_EQ(plan.size(), 1U);
    expect_rect(plan[0].source_rect, Rect{320, 360, 640, 360});
    expect_rect(plan[0].dest_rect, Rect{0, 0, 1920, 1080});
}

TEST(CompositionPlanTest, ClipsLayerOutsideCanvasAndShrinksSourceProportionally) {
    // 左に半分、下に半分はみ出す。
    const auto plan = plan_composition(scene_of({layer("layer-1", "src-a", {-0.5, 0.5, 1.0, 1.0})}),
                                       kCanvas, kFrames);
    ASSERT_EQ(plan.size(), 1U);
    expect_rect(plan[0].dest_rect, Rect{0, 540, 960, 540});
    expect_rect(plan[0].source_rect, Rect{640, 0, 640, 360});
}

TEST(CompositionPlanTest, SkipsLayersThatDrawNothing) {
    const auto plan =
        plan_composition(scene_of({
                             layer("layer-lost", "src-lost", {0, 0, 1, 1}),  // フレームのないソース
                             layer("layer-clear", "src-a", {0, 0, 1, 1}, {}, 0.0),  // 不透明度 0
                             layer("layer-out", "src-a", {1.0, 0, 0.5, 0.5}),  // キャンバスの外
                             layer("layer-ok", "src-b", {0, 0, 0.5, 0.5}, {}, 0.5),  // 描く
                         }),
                         kCanvas, kFrames);
    ASSERT_EQ(plan.size(), 1U);
    EXPECT_EQ(plan[0].layer_id, "layer-ok");
    EXPECT_DOUBLE_EQ(plan[0].opacity, 0.5);
}

TEST(CompositionPlanTest, KeepsZOrderFromBackToFront) {
    const auto plan = plan_composition(scene_of({layer("layer-back", "src-a", {0, 0, 1, 1}),
                                                 layer("layer-front", "src-b", {0, 0, 0.5, 0.5})}),
                                       kCanvas, kFrames);
    ASSERT_EQ(plan.size(), 2U);
    EXPECT_EQ(plan[0].layer_id, "layer-back");
    EXPECT_EQ(plan[1].layer_id, "layer-front");
}

TEST(CompositionPlanTest, SameLayoutScalesWithCanvasSize) {
    const auto scene = scene_of({layer("layer-1", "src-a", {0.25, 0.25, 0.5, 0.5})});
    const auto hd = plan_composition(scene, VideoCanvas{1280, 720, 30}, kFrames);
    ASSERT_EQ(hd.size(), 1U);
    expect_rect(hd[0].dest_rect, Rect{320, 180, 640, 360});
}

TEST(CompositionPlanTest, EmptySceneIsBlack) {
    EXPECT_TRUE(plan_composition(scene_of({}), kCanvas, kFrames).empty());
}

}  // namespace
}  // namespace vocroz::video
