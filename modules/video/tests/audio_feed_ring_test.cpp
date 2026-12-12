// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画と外部出力の音声のリング（AudioFeedRing、AudioFeedWriter、AudioFeedReader）の単体テスト。
// ブロックがサンプル位置付きで順に届くこと、満杯なら書き手が捨てて数えること、サンプル位置と
// カウンターの組がシーケンスロックで読めること、相手のプロセスが壊した値で範囲の外を
// 読み書きしないことを確かめる（docs/adr/0046-video-architecture.md）。

#include "vocroz/video/audio_feed_ring.h"

#include <algorithm>
#include <array>
#include <memory>

#include <gtest/gtest.h>

#include "vocroz/audio_core/graph_description.h"
#include "vocroz/audio_core/mixer.h"
#include "vocroz/video/audio_feed_reader.h"
#include "vocroz/video/audio_feed_writer.h"

#include "detail/audio_feed_layout.h"
#include "fakes/fake_audio_output.h"
#include "fakes/fake_audio_source.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_performance_counter.h"
#include "support/aligned_memory.h"

namespace vocroz::video {
namespace {

using audio_core::SampleClockAnchor;
using audio_core::StreamBlockTiming;
using testing::AlignedMemory;

class AudioFeedRingTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto ring = AudioFeedRing::create(memory_.span());
        ASSERT_TRUE(ring.has_value());
        writer_ = std::make_unique<AudioFeedWriter>(ring.value(), nullptr);
        auto attached = AudioFeedRing::attach(memory_.span());
        ASSERT_TRUE(attached.has_value());
        reader_ = std::make_unique<AudioFeedReader>(attached.value());
    }

    // 先頭のサンプル位置から決まる値で埋めた 1 ブロックを書く。
    void push(std::uint64_t first_sample, std::size_t frames = kAudioFeedFramesPerSlot,
              std::optional<SampleClockAnchor> anchor = std::nullopt) {
        std::array<float, kAudioFeedFramesPerSlot> left{};
        std::array<float, kAudioFeedFramesPerSlot> right{};
        left.fill(static_cast<float>(first_sample));
        right.fill(-static_cast<float>(first_sample));
        writer_->push_stereo(StreamBlockTiming{first_sample, anchor},
                             std::span<const float>(left).first(frames),
                             std::span<const float>(right).first(frames));
    }

    std::optional<AudioFeedBlock> read() {
        return reader_->read(left_, right_);
    }

    detail::AudioFeedHeader& header() {
        return *reinterpret_cast<detail::AudioFeedHeader*>(memory_.span().data());
    }

    AlignedMemory memory_{AudioFeedRing::required_bytes()};
    std::unique_ptr<AudioFeedWriter> writer_;
    std::unique_ptr<AudioFeedReader> reader_;
    std::array<float, kAudioFeedFramesPerSlot> left_{};
    std::array<float, kAudioFeedFramesPerSlot> right_{};
};

TEST(AudioFeedRingLayoutTest, HoldsTwoSecondsOfBlocks) {
    EXPECT_GE(kAudioFeedSlotCount * kAudioFeedFramesPerSlot, 2 * audio_core::kSampleRate);
    EXPECT_LT((kAudioFeedSlotCount - 1) * kAudioFeedFramesPerSlot, 2 * audio_core::kSampleRate);
}

TEST(AudioFeedRingLayoutTest, CreateRejectsSmallOrMisalignedMemory) {
    AlignedMemory memory(AudioFeedRing::required_bytes() + 64);
    EXPECT_EQ(
        AudioFeedRing::create(memory.span().first(AudioFeedRing::required_bytes() - 1)).error(),
        AudioFeedError::kTooSmall);
    EXPECT_EQ(AudioFeedRing::create(memory.span().subspan(8)).error(), AudioFeedError::kMisaligned);
}

TEST(AudioFeedRingLayoutTest, AttachRejectsUninitializedOrDifferentLayout) {
    AlignedMemory memory(AudioFeedRing::required_bytes());
    // ゼロのまま（作られていない）のメモリにはつながない。
    EXPECT_EQ(AudioFeedRing::attach(memory.span()).error(), AudioFeedError::kIncompatible);
    ASSERT_TRUE(AudioFeedRing::create(memory.span()).has_value());
    EXPECT_TRUE(AudioFeedRing::attach(memory.span()).has_value());

    auto& header = *reinterpret_cast<detail::AudioFeedHeader*>(memory.span().data());
    header.layout_version = kAudioFeedLayoutVersion + 1;
    EXPECT_EQ(AudioFeedRing::attach(memory.span()).error(), AudioFeedError::kIncompatible);
    header.layout_version = kAudioFeedLayoutVersion;
    header.slot_count = 1;
    EXPECT_EQ(AudioFeedRing::attach(memory.span()).error(), AudioFeedError::kIncompatible);
    EXPECT_EQ(AudioFeedRing::attach(memory.span().first(64)).error(), AudioFeedError::kTooSmall);
}

TEST_F(AudioFeedRingTest, ReadsBlocksInOrderWithSamplePositions) {
    push(0);
    push(kAudioFeedFramesPerSlot, 40);

    const auto first = read();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->first_sample, 0U);
    EXPECT_EQ(first->frames, kAudioFeedFramesPerSlot);
    EXPECT_FLOAT_EQ(left_[0], 0.0F);

    const auto second = read();
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second->first_sample, kAudioFeedFramesPerSlot);
    EXPECT_EQ(second->frames, 40U);
    EXPECT_FLOAT_EQ(left_[39], static_cast<float>(kAudioFeedFramesPerSlot));
    EXPECT_FLOAT_EQ(right_[39], -static_cast<float>(kAudioFeedFramesPerSlot));

    EXPECT_FALSE(read().has_value());
}

TEST_F(AudioFeedRingTest, WriterDropsBlocksWhenReaderStopsAndCountsThem) {
    // 読み手が止まっている間に、容量より 5 ブロック多く書く。
    for (std::size_t i = 0; i < kAudioFeedSlotCount + 5; ++i) {
        push(i * kAudioFeedFramesPerSlot);
    }
    EXPECT_EQ(reader_->dropped_blocks(), 5U);

    // 残っているのは最初の容量分。捨てたのは後から来たブロック。
    std::size_t count = 0;
    std::uint64_t last = 0;
    while (const auto block = read()) {
        last = block->first_sample;
        ++count;
    }
    EXPECT_EQ(count, kAudioFeedSlotCount);
    EXPECT_EQ(last, (kAudioFeedSlotCount - 1) * kAudioFeedFramesPerSlot);

    // 読み手が追いついたら、また書ける。
    push(1'000'000);
    const auto next = read();
    ASSERT_TRUE(next.has_value());
    EXPECT_EQ(next->first_sample, 1'000'000U);
}

TEST_F(AudioFeedRingTest, NewReaderSkipsBlocksWrittenBeforeItAttached) {
    push(0);
    push(kAudioFeedFramesPerSlot);
    // 再起動した pa-video の読み手。前のプロセスが読み残したブロックは読まない。
    AudioFeedReader restarted(AudioFeedRing::attach(memory_.span()).value());
    EXPECT_FALSE(restarted.read(left_, right_).has_value());
    push(2 * kAudioFeedFramesPerSlot);
    const auto block = restarted.read(left_, right_);
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->first_sample, 2 * kAudioFeedFramesPerSlot);
}

TEST_F(AudioFeedRingTest, PublishesAnchorWhenItChanges) {
    EXPECT_FALSE(reader_->read_anchor().has_value());
    push(0, kAudioFeedFramesPerSlot, SampleClockAnchor{0, 1000});
    EXPECT_EQ(reader_->read_anchor(), (SampleClockAnchor{0, 1000}));
    const auto sequence = header().anchor_sequence.load();

    // 同じコールバックの次のブロックは同じ組なので、書き換えない。
    push(kAudioFeedFramesPerSlot, kAudioFeedFramesPerSlot, SampleClockAnchor{0, 1000});
    EXPECT_EQ(header().anchor_sequence.load(), sequence);

    push(2 * kAudioFeedFramesPerSlot, kAudioFeedFramesPerSlot,
         SampleClockAnchor{2 * kAudioFeedFramesPerSlot, 6333});
    EXPECT_EQ(reader_->read_anchor(), (SampleClockAnchor{2 * kAudioFeedFramesPerSlot, 6333}));
    EXPECT_EQ(header().anchor_sequence.load(), sequence + 2);
}

TEST_F(AudioFeedRingTest, AnchorIsUnreadableWhileBeingWritten) {
    push(0, kAudioFeedFramesPerSlot, SampleClockAnchor{0, 1000});
    // 書き換えの途中（シーケンスが奇数）なら、組を使わない。
    header().anchor_sequence.fetch_add(1);
    EXPECT_FALSE(reader_->read_anchor().has_value());
}

TEST_F(AudioFeedRingTest, AnchorIsPublishedEvenWhenBlockIsDropped) {
    for (std::size_t i = 0; i < kAudioFeedSlotCount; ++i) {
        push(i * kAudioFeedFramesPerSlot);
    }
    // 満杯でも組は書く。pa-video は落としたブロックの区間の時刻も写せる。
    push(0, kAudioFeedFramesPerSlot, SampleClockAnchor{96000, 42});
    EXPECT_EQ(reader_->dropped_blocks(), 1U);
    EXPECT_EQ(reader_->read_anchor(), (SampleClockAnchor{96000, 42}));
}

TEST_F(AudioFeedRingTest, ReaderResynchronizesOnCorruptWriteIndex) {
    push(0);
    // 書き手のプロセスのメモリが壊れて、書き込み位置が読み手より容量以上先になった。
    header().write_index.store(10 * kAudioFeedSlotCount);
    EXPECT_FALSE(read().has_value());
    // 書き込み位置まで飛ばしたので、次からは普通に読める（書き手の位置とはずれたまま）。
    EXPECT_EQ(header().read_index.load(), 10 * kAudioFeedSlotCount);
}

TEST_F(AudioFeedRingTest, WriterTreatsCorruptReadIndexAsFull) {
    // 読み手のプロセスが、書き込み位置より先の読み取り位置を書いた。
    header().read_index.store(12345);
    push(0);
    EXPECT_EQ(reader_->dropped_blocks(), 1U);
    EXPECT_EQ(header().write_index.load(), 0U);
}

TEST_F(AudioFeedRingTest, ReaderClampsCorruptFrameCount) {
    push(0);
    reinterpret_cast<detail::AudioFeedSlot*>(memory_.span().data() + detail::kSlotsOffset)[0]
        .frames = 100000;
    const auto block = read();
    ASSERT_TRUE(block.has_value());
    EXPECT_EQ(block->frames, kAudioFeedFramesPerSlot);
}

TEST_F(AudioFeedRingTest, ReaderNeedsFullSlotBuffers) {
    push(0);
    std::array<float, 4> small{};
    EXPECT_FALSE(reader_->read(small, right_).has_value());
    // 読まなかったブロックは残っている。
    EXPECT_TRUE(read().has_value());
}

// 音声グラフのストリームタップにつなぎ、Mixer のサンプルクロックとカウンターの組が
// リングに届くことを確かめる。
TEST(AudioFeedWriterGraphTest, ReceivesMixerBlocksWithSampleClock) {
    AlignedMemory memory(AudioFeedRing::required_bytes());
    auto ring = AudioFeedRing::create(memory.span()).value();
    AudioFeedReader reader(AudioFeedRing::attach(memory.span()).value());

    common::FakeClock clock;
    audio_core::FakePerformanceCounter counter;
    counter.set(777);
    audio_core::Mixer mixer(audio_core::MixerConfig{}, clock, counter);
    audio_core::FakeAudioOutput output;
    class NullListener final : public audio_core::AudioDeviceListener {
    public:
        void on_device_lost() noexcept override {}
    } listener;
    ASSERT_TRUE(output.start(mixer, listener).has_value());

    const audio_core::NodeId source{1};
    const audio_core::NodeId tap{2};
    audio_core::GraphDescription graph;
    graph.nodes.push_back(audio_core::NodeSpec::make_source(
        source, std::make_shared<audio_core::FakeAudioSource>(
                    audio_core::FakeAudioSource::stereo(0.25F, -0.5F))));
    graph.nodes.push_back(audio_core::NodeSpec::make_timed_stream_tap(
        tap, std::make_shared<AudioFeedWriter>(ring, nullptr)));
    graph.connections.emplace_back(source, tap);
    ASSERT_TRUE(mixer.apply_graph(graph).has_value());

    (void)output.render_frames(2 * kAudioFeedFramesPerSlot);

    std::array<float, kAudioFeedFramesPerSlot> left{};
    std::array<float, kAudioFeedFramesPerSlot> right{};
    const auto first = reader.read(left, right);
    const auto second = reader.read(left, right);
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(first->first_sample, 0U);
    EXPECT_EQ(second->first_sample, kAudioFeedFramesPerSlot);
    EXPECT_FLOAT_EQ(left[0], 0.25F);
    EXPECT_FLOAT_EQ(right[0], -0.5F);
    EXPECT_EQ(reader.read_anchor(), (SampleClockAnchor{0, 777}));
}

}  // namespace
}  // namespace vocroz::video
