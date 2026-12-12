// SPDX-License-Identifier: AGPL-3.0-only
//
// VideoProduction（ソースとシーンの編集、番組のシーンの切り替え、ソースの喪失、保存と復元）の
// 単体テスト。

#include "vocroz/video/video_production.h"

#include <string>
#include <utility>

#include <gtest/gtest.h>

#include "vocroz/video/constants.h"

namespace vocroz::video {
namespace {

VideoSource display_source(std::string id, std::string device = R"(\\.\DISPLAY1)") {
    VideoSource source;
    source.id = std::move(id);
    source.name = "画面";
    source.kind = VideoSourceKind::kDisplay;
    source.display_device = std::move(device);
    return source;
}

VideoLayer layer(std::string id, std::string source_id) {
    VideoLayer l;
    l.id = std::move(id);
    l.source_id = std::move(source_id);
    return l;
}

VideoScene scene(std::string id, std::vector<VideoLayer> layers = {}) {
    VideoScene s;
    s.id = std::move(id);
    s.name = "シーン";
    s.layers = std::move(layers);
    return s;
}

// ソース 2 つ（src-a、src-b）とシーン 2 つ（scene-1 は src-a、scene-2 は両方を描く）。
VideoProduction sample_production() {
    VideoProduction p;
    EXPECT_TRUE(p.add_source(display_source("src-a")));
    EXPECT_TRUE(p.add_source(display_source("src-b", R"(\\.\DISPLAY2)")));
    EXPECT_TRUE(p.add_scene(scene("scene-1", {layer("layer-1", "src-a")})));
    EXPECT_TRUE(
        p.add_scene(scene("scene-2", {layer("layer-2", "src-a"), layer("layer-3", "src-b")})));
    return p;
}

TEST(VideoProductionTest, StartsWithDefaultCanvasAndBlackProgram) {
    const VideoProduction p;
    EXPECT_EQ(p.canvas(), VideoCanvas{});
    EXPECT_EQ(p.program_scene_id(), std::nullopt);
    EXPECT_TRUE(p.sources().empty());
    EXPECT_TRUE(p.scenes().empty());
}

TEST(VideoProductionTest, AddedSourceStartsPendingAndChangesTheList) {
    VideoProduction p;
    const auto change = p.add_source(display_source("src-a"));
    ASSERT_TRUE(change);
    EXPECT_TRUE(change.value().production);
    EXPECT_EQ(change.value().sources, std::vector<std::string>{"src-a"});
    EXPECT_EQ(p.find_source("src-a")->status, VideoSourceStatus::kPending);
}

TEST(VideoProductionTest, RejectsDuplicateOrInvalidSourceAndTooMany) {
    VideoProduction p;
    ASSERT_TRUE(p.add_source(display_source("src-a")));
    EXPECT_EQ(p.add_source(display_source("src-a")).error(), VideoEditError::kInvalid);
    EXPECT_EQ(p.add_source(display_source("ch1")).error(), VideoEditError::kInvalid);
    for (std::size_t i = 1; i < kMaxVideoSources; ++i) {
        ASSERT_TRUE(p.add_source(display_source("src-" + std::to_string(i))));
    }
    EXPECT_EQ(p.add_source(display_source("src-extra")).error(), VideoEditError::kTooMany);
}

TEST(VideoProductionTest, StillImageNeverCapturesCursor) {
    VideoProduction p;
    VideoSource still;
    still.id = "src-logo";
    still.kind = VideoSourceKind::kStillImage;
    still.still_image_path = "logo.png";
    still.capture_cursor = true;
    ASSERT_TRUE(p.add_source(still));
    EXPECT_FALSE(p.find_source("src-logo")->source.capture_cursor);
}

TEST(VideoProductionTest, RetargetingSourceResetsItsStatusButRenamingDoesNot) {
    auto p = sample_production();
    ASSERT_TRUE(p.apply_source_event("src-a", SourceStatusEvent::kAcquired));
    ASSERT_TRUE(p.apply_source_event("src-a", SourceStatusEvent::kLost));

    auto renamed = display_source("src-a");
    renamed.name = "メインの画面";
    const auto rename = p.set_source(renamed);
    ASSERT_TRUE(rename);
    EXPECT_EQ(rename.value().sources, std::vector<std::string>{"src-a"});
    EXPECT_FALSE(rename.value().production);
    EXPECT_EQ(p.find_source("src-a")->status, VideoSourceStatus::kLost);

    auto retargeted = renamed;
    retargeted.display_device = R"(\\.\DISPLAY3)";
    ASSERT_TRUE(p.set_source(retargeted));
    EXPECT_EQ(p.find_source("src-a")->status, VideoSourceStatus::kPending);
}

TEST(VideoProductionTest, SettingTheSameSourceChangesNothing) {
    auto p = sample_production();
    const auto change = p.set_source(display_source("src-a"));
    ASSERT_TRUE(change);
    EXPECT_TRUE(change.value().empty());
    EXPECT_EQ(p.set_source(display_source("src-x")).error(), VideoEditError::kNotFound);
}

TEST(VideoProductionTest, RemovingSourceRemovesItsLayersFromEveryScene) {
    auto p = sample_production();
    const auto change = p.remove_source("src-a");
    ASSERT_TRUE(change);
    EXPECT_TRUE(change.value().production);
    EXPECT_EQ(change.value().removed_sources, std::vector<std::string>{"src-a"});
    EXPECT_EQ(change.value().scenes, (std::vector<std::string>{"scene-1", "scene-2"}));
    EXPECT_TRUE(p.find_scene("scene-1")->layers.empty());
    ASSERT_EQ(p.find_scene("scene-2")->layers.size(), 1U);
    EXPECT_EQ(p.find_scene("scene-2")->layers[0].id, "layer-3");
    EXPECT_EQ(p.remove_source("src-a").error(), VideoEditError::kNotFound);
}

TEST(VideoProductionTest, SceneLayersMustReferToExistingSourcesWithUniqueIds) {
    auto p = sample_production();
    EXPECT_EQ(p.add_scene(scene("scene-3", {layer("layer-9", "src-x")})).error(),
              VideoEditError::kInvalid);
    EXPECT_EQ(p.add_scene(scene("scene-3", {layer("layer-9", "src-a"), layer("layer-9", "src-b")}))
                  .error(),
              VideoEditError::kInvalid);
    // レイヤーの ID はすべてのシーンを通して一意にする。
    EXPECT_EQ(p.add_scene(scene("scene-3", {layer("layer-1", "src-a")})).error(),
              VideoEditError::kInvalid);
    EXPECT_EQ(p.add_scene(scene("scene-1")).error(), VideoEditError::kInvalid);
    EXPECT_EQ(p.add_scene(scene("routing")).error(), VideoEditError::kInvalid);

    auto bad_geometry = layer("layer-9", "src-a");
    bad_geometry.geometry.opacity = 2.0;
    EXPECT_EQ(p.add_scene(scene("scene-3", {bad_geometry})).error(), VideoEditError::kInvalid);
    EXPECT_EQ(p.scenes().size(), 2U);
}

TEST(VideoProductionTest, SceneHasUpperBoundsOnLayersAndCount) {
    VideoProduction p;
    ASSERT_TRUE(p.add_source(display_source("src-a")));
    std::vector<VideoLayer> layers;
    for (std::size_t i = 0; i <= kMaxVideoLayersPerScene; ++i) {
        layers.push_back(layer("layer-" + std::to_string(i), "src-a"));
    }
    EXPECT_EQ(p.add_scene(scene("scene-big", layers)).error(), VideoEditError::kTooMany);
    for (std::size_t i = 0; i < kMaxVideoScenes; ++i) {
        ASSERT_TRUE(p.add_scene(scene("scene-" + std::to_string(i))));
    }
    EXPECT_EQ(p.add_scene(scene("scene-extra")).error(), VideoEditError::kTooMany);
}

TEST(VideoProductionTest, SetSceneReplacesLayersAndZOrder) {
    auto p = sample_production();
    // Z-order を入れ替え、レイヤーを 1 つ足す。
    const auto edited = scene("scene-2", {layer("layer-3", "src-b"), layer("layer-2", "src-a"),
                                          layer("layer-4", "src-b")});
    const auto change = p.set_scene(edited);
    ASSERT_TRUE(change);
    EXPECT_FALSE(change.value().production);
    EXPECT_EQ(change.value().scenes, std::vector<std::string>{"scene-2"});
    EXPECT_EQ(*p.find_scene("scene-2"), edited);
    // 変わらなければ何も変えない。
    EXPECT_TRUE(p.set_scene(edited).value().empty());
    EXPECT_EQ(p.set_scene(scene("scene-x")).error(), VideoEditError::kNotFound);
}

TEST(VideoProductionTest, ProgramSceneSwitchesOnlyToExistingSceneOrBlack) {
    auto p = sample_production();
    EXPECT_EQ(p.set_program_scene(std::string{"scene-x"}).error(), VideoEditError::kNotFound);
    const auto change = p.set_program_scene(std::string{"scene-2"});
    ASSERT_TRUE(change);
    EXPECT_TRUE(change.value().production);
    EXPECT_EQ(p.program_scene_id(), "scene-2");
    EXPECT_TRUE(p.set_program_scene(std::string{"scene-2"}).value().empty());
    ASSERT_TRUE(p.set_program_scene(std::nullopt));
    EXPECT_EQ(p.program_scene_id(), std::nullopt);
}

TEST(VideoProductionTest, ProgramSceneCannotBeRemoved) {
    auto p = sample_production();
    ASSERT_TRUE(p.set_program_scene(std::string{"scene-1"}));
    EXPECT_EQ(p.remove_scene("scene-1").error(), VideoEditError::kOnProgram);
    const auto change = p.remove_scene("scene-2");
    ASSERT_TRUE(change);
    EXPECT_EQ(change.value().removed_scenes, std::vector<std::string>{"scene-2"});
    EXPECT_EQ(p.remove_scene("scene-2").error(), VideoEditError::kNotFound);
}

TEST(VideoProductionTest, CanvasAcceptsOnlySupportedCombinations) {
    VideoProduction p;
    EXPECT_EQ(p.set_canvas({3840, 2160, 30}).error(), VideoEditError::kInvalid);
    const auto change = p.set_canvas({1280, 720, 60});
    ASSERT_TRUE(change);
    EXPECT_TRUE(change.value().production);
    EXPECT_EQ(p.canvas(), (VideoCanvas{1280, 720, 60}));
}

TEST(VideoProductionTest, LayerGeometryIsFoundByLayerIdAcrossScenes) {
    auto p = sample_production();
    LayerGeometry g;
    g.rect = Rect{0.5, 0.5, 0.5, 0.5};
    g.opacity = 0.5;
    const auto change = p.set_layer_geometry("layer-3", g);
    ASSERT_TRUE(change);
    EXPECT_EQ(change.value().scenes, std::vector<std::string>{"scene-2"});
    EXPECT_EQ(p.find_scene("scene-2")->layers[1].geometry, g);
    EXPECT_TRUE(p.set_layer_geometry("layer-3", g).value().empty());
    EXPECT_EQ(p.set_layer_geometry("layer-x", g).error(), VideoEditError::kNotFound);
    g.rect.width = 0.0;
    EXPECT_EQ(p.set_layer_geometry("layer-3", g).error(), VideoEditError::kInvalid);
}

TEST(VideoProductionTest, LostSourceStaysLostUntilReset) {
    auto p = sample_production();
    EXPECT_EQ(p.apply_source_event("src-a", SourceStatusEvent::kAcquired),
              VideoSourceStatus::kActive);
    EXPECT_EQ(p.apply_source_event("src-a", SourceStatusEvent::kLost), VideoSourceStatus::kLost);
    EXPECT_EQ(p.apply_source_event("src-a", SourceStatusEvent::kAcquired), std::nullopt);
    EXPECT_EQ(p.apply_source_event("src-x", SourceStatusEvent::kLost), std::nullopt);

    const auto reset = p.reset_all_sources();
    // src-b は PENDING のままなので変わらない。
    EXPECT_EQ(reset, std::vector<std::string>{"src-a"});
    EXPECT_EQ(p.find_source("src-a")->status, VideoSourceStatus::kPending);
}

TEST(VideoProductionTest, SnapshotRestoresEverythingExceptStatus) {
    auto p = sample_production();
    ASSERT_TRUE(p.set_canvas({1280, 720, 30}));
    ASSERT_TRUE(p.set_program_scene(std::string{"scene-2"}));
    ASSERT_TRUE(p.apply_source_event("src-a", SourceStatusEvent::kAcquired));

    VideoProduction restored;
    EXPECT_FALSE(restored.restore(p.snapshot()));
    EXPECT_EQ(restored.snapshot(), p.snapshot());
    EXPECT_EQ(restored.find_source("src-a")->status, VideoSourceStatus::kPending);
}

TEST(VideoProductionTest, RestoreDropsInvalidItemsAndFallsBackToBlack) {
    ProductionSnapshot saved;
    saved.canvas = VideoCanvas{1, 1, 1};
    saved.sources = {display_source("src-a"), display_source("bad")};
    // scene-2 は捨てたソースを描くので戻せない。番組だったので黒い画面にする。
    saved.scenes = {scene("scene-1", {layer("layer-1", "src-a")}),
                    scene("scene-2", {layer("layer-2", "bad")})};
    saved.program_scene_id = "scene-2";

    VideoProduction p;
    EXPECT_TRUE(p.restore(saved));
    EXPECT_EQ(p.canvas(), VideoCanvas{});
    ASSERT_EQ(p.sources().size(), 1U);
    ASSERT_EQ(p.scenes().size(), 1U);
    EXPECT_EQ(p.scenes()[0].id, "scene-1");
    EXPECT_EQ(p.program_scene_id(), std::nullopt);
}

}  // namespace
}  // namespace vocroz::video
