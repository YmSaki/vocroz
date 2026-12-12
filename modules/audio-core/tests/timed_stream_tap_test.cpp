// SPDX-License-Identifier: AGPL-3.0-only
//
// サンプル位置付きのストリームタップ（TimedAudioStreamSink）と、Mixer のサンプルクロックの
// 単体テスト。映像のプロセスへ渡す音声のブロックに、エンジンのサンプルクロックの位置と、
// コールバックの先頭のサンプル位置とカウンターの組が付くことを確かめる
// （docs/adr/0046-video-architecture.md）。

#include <memory>

#include <gtest/gtest.h>

#include "vocroz/audio_core/constants.h"
#include "vocroz/audio_core/graph_description.h"
#include "vocroz/audio_core/mixer.h"

#include "fakes/fake_audio_output.h"
#include "fakes/fake_audio_source.h"
#include "fakes/fake_audio_stream_sink.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_performance_counter.h"
#include "fakes/fake_timed_audio_stream_sink.h"

namespace vocroz::audio_core {
namespace {

constexpr NodeId kSource{1};
constexpr NodeId kStrip{2};
constexpr NodeId kBus{3};
constexpr NodeId kTap{4};
constexpr FaderId kStripFader{1};
constexpr FaderId kBusFader{2};
constexpr float kTolerance = 1e-5F;

class NullListener final : public AudioDeviceListener {
public:
    void on_device_lost() noexcept override {}
};

GraphDescription make_graph(std::shared_ptr<TimedAudioStreamSink> sink) {
    GraphDescription graph;
    graph.nodes.push_back(NodeSpec::make_source(
        kSource, std::make_shared<FakeAudioSource>(FakeAudioSource::stereo(0.2F, 0.4F))));
    graph.nodes.push_back(NodeSpec::make_strip(kStrip, kStripFader, std::nullopt, 0, 2));
    graph.nodes.push_back(NodeSpec::make_bus(kBus, kBusFader, std::nullopt));
    graph.nodes.push_back(NodeSpec::make_timed_stream_tap(kTap, std::move(sink)));
    graph.connections.emplace_back(kSource, kStrip);
    graph.connections.emplace_back(kStrip, kBus);
    graph.connections.emplace_back(kBus, kTap);
    return graph;
}

class TimedStreamTapTest : public ::testing::Test {
protected:
    void start(Mixer& mixer) {
        ASSERT_TRUE(output_.start(mixer, listener_).has_value());
        ASSERT_TRUE(mixer.apply_graph(make_graph(sink_)).has_value());
        ASSERT_TRUE(mixer.set_fader_muted(kStripFader, false).has_value());
        ASSERT_TRUE(mixer.set_fader_muted(kBusFader, false).has_value());
    }

    common::FakeClock clock_;
    FakePerformanceCounter counter_;
    FakeAudioOutput output_;
    NullListener listener_;
    std::shared_ptr<FakeTimedAudioStreamSink> sink_ = std::make_shared<FakeTimedAudioStreamSink>();
};

TEST_F(TimedStreamTapTest, BlocksCarryContinuousSamplePositions) {
    Mixer mixer(MixerConfig{}, clock_, counter_);
    start(mixer);
    (void)output_.render_frames(kBlockSize * 2);
    (void)output_.render_frames(kBlockSize);

    const auto blocks = sink_->blocks();
    ASSERT_EQ(blocks.size(), 3U);
    EXPECT_EQ(blocks[0].timing.first_sample, 0U);
    EXPECT_EQ(blocks[1].timing.first_sample, kBlockSize);
    EXPECT_EQ(blocks[2].timing.first_sample, kBlockSize * 2);
    EXPECT_EQ(sink_->received(), kBlockSize * 3);
}

TEST_F(TimedStreamTapTest, AnchorIsReadOnceAtCallbackStart) {
    Mixer mixer(MixerConfig{}, clock_, counter_);
    start(mixer);
    counter_.set(1000);
    // 1 回のコールバックを kBlockSize ごとに 2 つに分けても、組はコールバックの先頭の 1 つ。
    (void)output_.render_frames(kBlockSize * 2);
    counter_.set(5000);
    (void)output_.render_frames(kBlockSize);

    const auto blocks = sink_->blocks();
    ASSERT_EQ(blocks.size(), 3U);
    const SampleClockAnchor first{0, 1000};
    const SampleClockAnchor second{kBlockSize * 2, 5000};
    EXPECT_EQ(blocks[0].timing.anchor, first);
    EXPECT_EQ(blocks[1].timing.anchor, first);
    EXPECT_EQ(blocks[2].timing.anchor, second);
}

TEST_F(TimedStreamTapTest, NoAnchorWithoutCounter) {
    Mixer mixer(MixerConfig{}, clock_);
    start(mixer);
    (void)output_.render_frames(kBlockSize);

    ASSERT_EQ(sink_->blocks().size(), 1U);
    EXPECT_FALSE(sink_->blocks()[0].timing.anchor.has_value());
}

TEST_F(TimedStreamTapTest, ReceivesStereoBusOutputPostFader) {
    Mixer mixer(MixerConfig{}, clock_, counter_);
    start(mixer);
    // 既定のランプ（10ms）が終わるまで流す。
    (void)output_.render_frames(1024);

    const auto blocks = sink_->blocks();
    ASSERT_FALSE(blocks.empty());
    EXPECT_NEAR(blocks.back().last_left, 0.2F, kTolerance);
    EXPECT_NEAR(blocks.back().last_right, 0.4F, kTolerance);
}

TEST_F(TimedStreamTapTest, SampleClockCountsRenderedFrames) {
    Mixer mixer(MixerConfig{}, clock_, counter_);
    EXPECT_EQ(mixer.sample_clock(), 0U);
    ASSERT_TRUE(output_.start(mixer, listener_).has_value());
    // グラフがなく無音を出す間も、サンプルクロックは進む。
    (void)output_.render_frames(300);
    EXPECT_EQ(mixer.sample_clock(), 300U);
    (void)output_.render_frames(kBlockSize);
    EXPECT_EQ(mixer.sample_clock(), 300U + kBlockSize);
}

TEST_F(TimedStreamTapTest, ValidatorRejectsTapWithBothOrNoSinks) {
    Mixer mixer(MixerConfig{}, clock_, counter_);
    GraphDescription none = make_graph(nullptr);
    ASSERT_FALSE(mixer.validate_graph(none).has_value());
    EXPECT_EQ(mixer.validate_graph(none).error(), GraphError::kMissingSink);

    GraphDescription both = make_graph(sink_);
    both.nodes.back().stream_sink = std::make_shared<FakeAudioStreamSink>();
    ASSERT_FALSE(mixer.validate_graph(both).has_value());
    EXPECT_EQ(mixer.validate_graph(both).error(), GraphError::kMissingSink);
}

}  // namespace
}  // namespace vocroz::audio_core
