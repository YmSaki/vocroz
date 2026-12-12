// SPDX-License-Identifier: AGPL-3.0-only
//
// ソース、レイヤーの値の規則の単体テスト。

#include "production_rules.h"

#include <limits>
#include <string>

#include <gtest/gtest.h>

#include "vocroz/video/constants.h"

namespace vocroz::video {
namespace {

VideoSource window_source() {
    VideoSource source;
    source.id = "src-1";
    source.name = "スライド";
    source.kind = VideoSourceKind::kWindow;
    source.window_executable = "POWERPNT.EXE";
    source.window_title = "スライド ショー";
    return source;
}

TEST(ProductionRulesTest, IdNeedsPrefixAndSuffix) {
    EXPECT_TRUE(is_valid_id("src-1", kVideoSourceIdPrefix));
    EXPECT_FALSE(is_valid_id("src-", kVideoSourceIdPrefix));
    EXPECT_FALSE(is_valid_id("scene-1", kVideoSourceIdPrefix));
    EXPECT_FALSE(is_valid_id("src-" + std::string(kMaxVideoIdBytes, 'a'), kVideoSourceIdPrefix));
}

TEST(ProductionRulesTest, StillImagePathMustStayInsideTheMediaFolder) {
    EXPECT_TRUE(is_valid_still_image_path("logo.png"));
    EXPECT_TRUE(is_valid_still_image_path("images/2026/logo.png"));
    EXPECT_FALSE(is_valid_still_image_path(""));
    EXPECT_FALSE(is_valid_still_image_path("/etc/logo.png"));
    EXPECT_FALSE(is_valid_still_image_path("C:/logo.png"));
    EXPECT_FALSE(is_valid_still_image_path("images\\logo.png"));
    EXPECT_FALSE(is_valid_still_image_path("../logo.png"));
    EXPECT_FALSE(is_valid_still_image_path("images/../../logo.png"));
    EXPECT_FALSE(is_valid_still_image_path("./logo.png"));
    EXPECT_FALSE(is_valid_still_image_path("images//logo.png"));
    EXPECT_FALSE(is_valid_still_image_path("images/"));
}

TEST(ProductionRulesTest, SourceNeedsOnlyTheIdentifiersOfItsKind) {
    EXPECT_TRUE(is_valid_source(window_source()));

    auto no_title = window_source();
    no_title.window_title.clear();
    EXPECT_FALSE(is_valid_source(no_title));

    auto mixed = window_source();
    mixed.display_device = R"(\\.\DISPLAY1)";
    EXPECT_FALSE(is_valid_source(mixed));

    VideoSource display;
    display.id = "src-2";
    display.kind = VideoSourceKind::kDisplay;
    display.display_device = R"(\\.\DISPLAY1)";
    EXPECT_TRUE(is_valid_source(display));

    VideoSource still;
    still.id = "src-3";
    still.kind = VideoSourceKind::kStillImage;
    still.still_image_path = "logo.png";
    EXPECT_TRUE(is_valid_source(still));
    still.still_image_path = "../logo.png";
    EXPECT_FALSE(is_valid_source(still));
}

TEST(ProductionRulesTest, SourceNameHasAnUpperBound) {
    auto source = window_source();
    source.name = std::string(kMaxVideoNameBytes, 'a');
    EXPECT_TRUE(is_valid_source(source));
    source.name.push_back('a');
    EXPECT_FALSE(is_valid_source(source));
}

TEST(ProductionRulesTest, GeometryAcceptsPartlyOutsidePlacementAndCrop) {
    LayerGeometry g;
    EXPECT_TRUE(is_valid_geometry(g));
    g.rect = Rect{-0.5, 0.75, 0.5, 0.5};
    g.crop = CropInsets{0.1, 0.2, 0.3, 0.4};
    g.opacity = 0.0;
    EXPECT_TRUE(is_valid_geometry(g));
}

TEST(ProductionRulesTest, GeometryRejectsEmptyOrOutOfRangeValues) {
    const auto rejects = [](auto mutate) {
        LayerGeometry g;
        mutate(g);
        return !is_valid_geometry(g);
    };
    EXPECT_TRUE(rejects([](LayerGeometry& g) { g.rect.width = 0.0; }));
    EXPECT_TRUE(rejects([](LayerGeometry& g) { g.rect.height = -1.0; }));
    EXPECT_TRUE(rejects([](LayerGeometry& g) { g.rect.width = kMaxLayerExtent + 0.1; }));
    EXPECT_TRUE(rejects([](LayerGeometry& g) { g.rect.x = -kMaxLayerExtent - 0.1; }));
    EXPECT_TRUE(
        rejects([](LayerGeometry& g) { g.rect.y = std::numeric_limits<double>::quiet_NaN(); }));
    EXPECT_TRUE(rejects([](LayerGeometry& g) { g.crop.left = -0.1; }));
    EXPECT_TRUE(rejects([](LayerGeometry& g) { g.crop = CropInsets{0.5, 0.0, 0.5, 0.0}; }));
    EXPECT_TRUE(rejects([](LayerGeometry& g) { g.crop = CropInsets{0.0, 0.6, 0.0, 0.4}; }));
    EXPECT_TRUE(rejects([](LayerGeometry& g) { g.opacity = 1.5; }));
    EXPECT_TRUE(
        rejects([](LayerGeometry& g) { g.opacity = std::numeric_limits<double>::infinity(); }));
}

}  // namespace
}  // namespace vocroz::video
