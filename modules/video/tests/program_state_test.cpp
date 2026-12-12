// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video へ送る状態（make_program_state()）の単体テスト。

#include "vocroz/video/program_state.h"

#include <gtest/gtest.h>

namespace vocroz::video {
namespace {

ProductionSnapshot snapshot_with_two_scenes() {
    ProductionSnapshot snapshot;
    snapshot.canvas = VideoCanvas{1280, 720, 60};
    VideoSource source;
    source.id = "src-a";
    source.name = "カメラの窓";
    source.kind = VideoSourceKind::kDisplay;
    source.display_device = R"(\\.\DISPLAY1)";
    snapshot.sources = {source};
    snapshot.scenes = {
        VideoScene{"scene-1", "本番", {VideoLayer{"layer-1", "src-a", LayerGeometry{}}}},
        VideoScene{"scene-2", "準備中", {}},
    };
    snapshot.program_scene_id = "scene-1";
    return snapshot;
}

TEST(ProgramStateTest, CarriesCanvasAllSourcesAndOnlyTheProgramScene) {
    const auto state = make_program_state(snapshot_with_two_scenes(), "C:/Media");
    EXPECT_EQ(state.canvas, (VideoCanvas{1280, 720, 60}));
    ASSERT_EQ(state.sources.size(), 1U);
    EXPECT_EQ(state.sources[0].id, "src-a");
    EXPECT_EQ(state.sources[0].display_device, R"(\\.\DISPLAY1)");
    // 表示名は pa-video が使わないので送らない。
    EXPECT_TRUE(state.sources[0].name.empty());
    ASSERT_TRUE(state.program.has_value());
    EXPECT_EQ(state.program->id, "scene-1");
    EXPECT_TRUE(state.program->name.empty());
    EXPECT_EQ(state.program->layers.size(), 1U);
    // 静止画はメディアフォルダからの相対パスなので、フォルダも一緒に送る。
    EXPECT_EQ(state.media_folder, "C:/Media");
}

TEST(ProgramStateTest, BlackScreenWhenNoProgramScene) {
    auto snapshot = snapshot_with_two_scenes();
    snapshot.program_scene_id.reset();
    EXPECT_FALSE(make_program_state(snapshot, "C:/Media").program.has_value());
    snapshot.program_scene_id = "scene-missing";
    EXPECT_FALSE(make_program_state(snapshot, "C:/Media").program.has_value());
}

}  // namespace
}  // namespace vocroz::video
