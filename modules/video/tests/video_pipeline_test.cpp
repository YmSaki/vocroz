// SPDX-License-Identifier: AGPL-3.0-only
//
// VideoPipeline の単体テスト。合成の周期、シーンの切り替え、レイヤーの配置と Z-order、喪失した
// ソースを描かないこと、フレームを捨てる規則、プレビューの頻度、デバイスの喪失からの作り直し、
// ソースの破棄の時期を、フェイクの部品と仮想の QPC で確かめる。

#include "vocroz/video/video_pipeline.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/video/constants.h"

#include "fakes/fake_compositor.h"
#include "fakes/fake_frame_handle.h"
#include "fakes/fake_frame_source_factory.h"
#include "fakes/fake_preview_encoder.h"

namespace vocroz::video {
namespace {

constexpr std::int64_t kFrequency = 10'000'000;
constexpr std::int64_t kStart = 1'000'000'000;

// 30 fps の周期 index の時刻（CompositionClock と同じ数え方）。
constexpr std::int64_t tick_time(std::int64_t index) {
    return kStart + index * kFrequency / 30;
}

VideoSource window_source(const std::string& id, const std::string& title) {
    VideoSource source;
    source.id = id;
    source.kind = VideoSourceKind::kWindow;
    source.window_executable = "app.exe";
    source.window_title = title;
    return source;
}

VideoLayer layer(const std::string& id, const std::string& source_id, Rect rect,
                 double opacity = 1.0) {
    return VideoLayer{id, source_id, LayerGeometry{rect, CropInsets{}, opacity}};
}

class VideoPipelineTest : public ::testing::Test {
protected:
    VideoPipelineTest()
        : compositor_(std::make_shared<FakeCompositor>()),
          preview_(std::make_shared<FakePreviewEncoder>()),
          pipeline_(factory_, VideoPipeline::Renderer{compositor_, preview_}, kFrequency) {}

    // 2 つのソースと、それを重ねたシーン（奥が a、手前が b）を番組に出した状態。
    static VideoProgramState two_layer_state() {
        VideoProgramState state;
        state.sources = {window_source("src-a", "A"), window_source("src-b", "B")};
        state.program = VideoScene{"scene-1",
                                   "",
                                   {layer("layer-a", "src-a", Rect{0.0, 0.0, 1.0, 1.0}),
                                    layer("layer-b", "src-b", Rect{0.5, 0.5, 0.5, 0.5}, 0.5)}};
        return state;
    }

    // 周期 index の時刻に起きて合成する。
    std::int64_t tick_at(std::int64_t index) {
        return pipeline_.compose_tick(tick_time(index));
    }

    FakeFrameSourceFactory factory_;
    std::shared_ptr<FakeCompositor> compositor_;
    std::shared_ptr<FakePreviewEncoder> preview_;
    VideoPipeline pipeline_;
};

TEST_F(VideoPipelineTest, StartsCapturingEverySourceAndReportsAcquired) {
    pipeline_.apply_state(two_layer_state());
    ASSERT_EQ(factory_.created.size(), 2U);
    EXPECT_NE(factory_.source("src-a"), nullptr);
    EXPECT_NE(factory_.source("src-b"), nullptr);
    EXPECT_EQ(pipeline_.take_source_reports(),
              (std::vector<SourceReport>{{"src-a", SourceStatusEvent::kAcquired},
                                         {"src-b", SourceStatusEvent::kAcquired}}));
    // 同じ状態を受け取り直しても、取り込みを始め直さない。
    pipeline_.apply_state(two_layer_state());
    EXPECT_EQ(factory_.created.size(), 2U);
    EXPECT_TRUE(pipeline_.take_source_reports().empty());
}

TEST_F(VideoPipelineTest, ReloadsStillImagesWhenMediaFolderChanges) {
    // 静止画はメディアフォルダからの相対パスなので、フォルダが変わったら読み直す。ウィンドウの
    // 取り込みはフォルダに関係しないので続ける。
    auto state = two_layer_state();
    VideoSource still;
    still.id = "src-still";
    still.kind = VideoSourceKind::kStillImage;
    still.still_image_path = "logo.png";
    state.sources.push_back(still);
    state.media_folder = "C:/Media";
    pipeline_.apply_state(state);
    ASSERT_EQ(factory_.created.size(), 3U);
    EXPECT_EQ(factory_.media_folders.back(), "C:/Media");

    state.media_folder = "D:/Takes";
    pipeline_.apply_state(state);
    ASSERT_EQ(factory_.created.size(), 4U);
    EXPECT_EQ(factory_.created.back().id, "src-still");
    EXPECT_EQ(factory_.media_folders.back(), "D:/Takes");
}

TEST_F(VideoPipelineTest, ComposesProgramLayersBackToFrontWithTheirPlacement) {
    pipeline_.apply_state(two_layer_state());
    pipeline_.set_preview_enabled(true);
    factory_.source("src-a")->push(make_fake_frame(11, {1920, 1080}));
    factory_.source("src-b")->push(make_fake_frame(22, {1280, 720}));

    (void)tick_at(0);

    ASSERT_EQ(compositor_->composed, 1U);
    ASSERT_EQ(compositor_->last_items.size(), 2U);
    EXPECT_EQ(fake_frame_serial(compositor_->last_items[0].frame), 11U);
    EXPECT_EQ(compositor_->last_items[0].dest_rect, (Rect{0.0, 0.0, 1920.0, 1080.0}));
    EXPECT_EQ(fake_frame_serial(compositor_->last_items[1].frame), 22U);
    EXPECT_EQ(compositor_->last_items[1].dest_rect, (Rect{960.0, 540.0, 960.0, 540.0}));
    EXPECT_EQ(compositor_->last_items[1].source_rect, (Rect{0.0, 0.0, 1280.0, 720.0}));
    EXPECT_DOUBLE_EQ(compositor_->last_items[1].opacity, 0.5);
    EXPECT_EQ(preview_->last_size, kPreviewSize);
    EXPECT_TRUE(pipeline_.take_preview().has_value());
    EXPECT_FALSE(pipeline_.take_preview().has_value());
}

TEST_F(VideoPipelineTest, DoesNotComposeWhileNobodyUsesTheFrames) {
    pipeline_.apply_state(two_layer_state());
    for (std::int64_t i = 0; i < 10; ++i) {
        (void)tick_at(i);
    }
    // プレビューを購読しておらず、エンコーダーも使っていなければ GPU を使わない。
    EXPECT_EQ(compositor_->composed, 0U);
}

TEST_F(VideoPipelineTest, SwitchesProgramSceneOnTheNextTick) {
    pipeline_.apply_state(two_layer_state());
    pipeline_.set_preview_enabled(true);
    factory_.source("src-a")->push(make_fake_frame(11, {1920, 1080}));
    factory_.source("src-b")->push(make_fake_frame(22, {1920, 1080}));
    (void)tick_at(0);
    ASSERT_EQ(compositor_->last_items.size(), 2U);

    auto state = two_layer_state();
    state.program = VideoScene{"scene-2", "", {layer("layer-c", "src-b", Rect{0, 0, 1, 1})}};
    pipeline_.apply_state(state);
    // ソースは変わらないので取り込みは続ける。
    EXPECT_EQ(factory_.created.size(), 2U);
    (void)tick_at(3);
    ASSERT_EQ(compositor_->last_items.size(), 1U);
    EXPECT_EQ(fake_frame_serial(compositor_->last_items[0].frame), 22U);

    // 黒い画面のシーン（null）は、何も描かない合成。
    state.program.reset();
    pipeline_.apply_state(state);
    (void)tick_at(6);
    EXPECT_EQ(compositor_->composed, 3U);
    EXPECT_TRUE(compositor_->last_items.empty());
}

TEST_F(VideoPipelineTest, LostSourceIsTransparentAndIsNotCapturedAgainUntilItsTargetChanges) {
    pipeline_.apply_state(two_layer_state());
    (void)pipeline_.take_source_reports();
    pipeline_.set_preview_enabled(true);
    factory_.source("src-a")->push(make_fake_frame(11, {1920, 1080}));
    factory_.source("src-b")->push(make_fake_frame(22, {1920, 1080}));

    factory_.source("src-a")->lose();
    EXPECT_EQ(pipeline_.take_source_reports(),
              (std::vector<SourceReport>{{"src-a", SourceStatusEvent::kLost}}));
    (void)tick_at(0);
    ASSERT_EQ(compositor_->last_items.size(), 1U);
    EXPECT_EQ(fake_frame_serial(compositor_->last_items[0].frame), 22U);

    // 同じ対象のままなら取り込み直さない（ほかの窓へ暗黙に切り替えない）。
    pipeline_.apply_state(two_layer_state());
    EXPECT_EQ(factory_.created.size(), 2U);

    // 対象を設定し直したら探し直す。前の取り込みの遅れた喪失の知らせは捨てる。
    auto state = two_layer_state();
    state.sources[0].window_title = "A2";
    auto* old_source = factory_.source("src-a");
    ASSERT_NE(old_source, nullptr);
    pipeline_.apply_state(state);
    EXPECT_EQ(factory_.created.size(), 3U);
    old_source->lose();
    EXPECT_EQ(pipeline_.take_source_reports(),
              (std::vector<SourceReport>{{"src-a", SourceStatusEvent::kAcquired}}));
}

TEST_F(VideoPipelineTest, ReportsSourcesThatCannotBeCaptured) {
    factory_.failures["src-a"] = VideoIoError::kSourceUnavailable;
    factory_.failures["src-b"] = VideoIoError::kUnsupported;
    pipeline_.apply_state(two_layer_state());
    EXPECT_EQ(pipeline_.take_source_reports(),
              (std::vector<SourceReport>{{"src-a", SourceStatusEvent::kLost},
                                         {"src-b", SourceStatusEvent::kUnsupported}}));
    EXPECT_FALSE(pipeline_.device_lost());
}

TEST_F(VideoPipelineTest, SkipsLateTicksAndComposesOnlyTheLatest) {
    pipeline_.apply_state(two_layer_state());
    pipeline_.set_preview_enabled(true);
    EXPECT_EQ(tick_at(0), tick_time(1));
    // 次の周期の前に起きたら何もしない。
    EXPECT_EQ(pipeline_.compose_tick(tick_time(1) - 1), tick_time(1));
    // 周期 1〜3 を寝過ごして周期 4 に起きたら、周期 4 だけを合成し、3 周期を飛ばす。
    EXPECT_EQ(tick_at(4), tick_time(5));
    EXPECT_EQ(compositor_->composed, 2U);
    EXPECT_EQ(pipeline_.stats().skipped, 3U);
}

TEST_F(VideoPipelineTest, MakesAtMostTenPreviewsPerSecond) {
    auto state = two_layer_state();
    state.canvas.fps = 60;
    pipeline_.apply_state(state);
    pipeline_.set_preview_enabled(true);
    for (std::int64_t i = 0; i < 60; ++i) {
        // 起きる時刻が少し揺れても、上限の間隔の周期を取りこぼさない。
        (void)pipeline_.compose_tick(kStart + (kFrequency * i) / 60 + (i % 3));
    }
    EXPECT_EQ(preview_->encoded, 10);

    // 購読をやめたら作らず、残っていた 1 枚も捨てる。
    pipeline_.set_preview_enabled(false);
    EXPECT_FALSE(pipeline_.take_preview().has_value());
    const int before = preview_->encoded;
    for (std::int64_t i = 60; i < 120; ++i) {
        (void)pipeline_.compose_tick(kStart + (kFrequency * i) / 60);
    }
    EXPECT_EQ(preview_->encoded, before);
}

TEST_F(VideoPipelineTest, EncoderQueueHoldsTwoFramesAndDropsTheRest) {
    pipeline_.apply_state(two_layer_state());
    pipeline_.encoder_queue().open();
    for (std::int64_t i = 0; i < 3; ++i) {
        (void)tick_at(i);
    }
    EXPECT_EQ(pipeline_.stats().composed, 3U);
    EXPECT_EQ(pipeline_.stats().encoder_dropped, 1U);
    const auto first = pipeline_.encoder_queue().pop();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(fake_frame_serial(first->frame), 1U);
    EXPECT_EQ(first->compose_qpc, tick_time(0));
    const auto second = pipeline_.encoder_queue().pop();
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->compose_qpc, tick_time(1));
    EXPECT_FALSE(pipeline_.encoder_queue().pop().has_value());
}

TEST_F(VideoPipelineTest, StopsComposingAfterDeviceLossUntilTheRendererIsReplaced) {
    pipeline_.apply_state(two_layer_state());
    (void)pipeline_.take_source_reports();
    pipeline_.set_preview_enabled(true);
    compositor_->failure = VideoIoError::kDeviceLost;
    (void)tick_at(0);
    EXPECT_TRUE(pipeline_.device_lost());
    (void)tick_at(3);
    EXPECT_EQ(compositor_->composed, 0U);

    // 作り直した部品に替えると、ソースも新しいデバイスで取り込み直す。
    auto compositor = std::make_shared<FakeCompositor>();
    pipeline_.replace_renderer(VideoPipeline::Renderer{compositor, preview_});
    EXPECT_FALSE(pipeline_.device_lost());
    EXPECT_EQ(factory_.created.size(), 4U);
    (void)tick_at(6);
    EXPECT_EQ(compositor->composed, 1U);
}

TEST_F(VideoPipelineTest, RetriesSourcesThatFailedBecauseTheDeviceWasLost) {
    factory_.failures["src-a"] = VideoIoError::kDeviceLost;
    pipeline_.apply_state(two_layer_state());
    EXPECT_TRUE(pipeline_.device_lost());
    // 状態は知らせない（作り直した後に取り込めるかで決まる）。
    EXPECT_EQ(pipeline_.take_source_reports(),
              (std::vector<SourceReport>{{"src-b", SourceStatusEvent::kAcquired}}));
    factory_.failures.clear();
    pipeline_.replace_renderer(VideoPipeline::Renderer{compositor_, preview_});
    EXPECT_NE(factory_.source("src-a"), nullptr);
}

TEST_F(VideoPipelineTest, CountsCompositionAndPreviewFailures) {
    pipeline_.apply_state(two_layer_state());
    pipeline_.set_preview_enabled(true);
    preview_->jpeg_bytes = kMaxPreviewJpegBytes + 1;
    (void)tick_at(0);
    compositor_->failure = VideoIoError::kEncodeFailed;
    (void)tick_at(3);
    EXPECT_EQ(pipeline_.stats().failures, 2U);
    EXPECT_FALSE(pipeline_.device_lost());
}

TEST_F(VideoPipelineTest, DestroysRemovedSourcesOnlyAfterTheComposeThreadMovesOn) {
    pipeline_.apply_state(two_layer_state());
    (void)tick_at(0);  // 合成スレッドが今の設定を取り込む。
    auto state = two_layer_state();
    state.sources.pop_back();
    state.program->layers.pop_back();
    pipeline_.apply_state(state);
    // 合成スレッドがまだ前の設定（src-b を含む）を使っているかもしれないので、破棄しない。
    EXPECT_NE(factory_.source("src-b"), nullptr);
    (void)tick_at(1);
    // 合成スレッドが新しい設定に移っても、破棄はコントロールスレッドの release_retired() で行う。
    EXPECT_NE(factory_.source("src-b"), nullptr);
    pipeline_.release_retired();
    EXPECT_EQ(factory_.source("src-b"), nullptr);
    EXPECT_NE(factory_.source("src-a"), nullptr);
}

}  // namespace
}  // namespace vocroz::video
