// SPDX-License-Identifier: AGPL-3.0-only
//
// フレームを捨てる規則（FrameDropPolicy）の単体テスト。

#include "vocroz/video/frame_drop_policy.h"

#include <cstdint>

#include <gtest/gtest.h>

namespace vocroz::video {
namespace {

constexpr std::int64_t kQpcFrequency = 10'000'000;
constexpr std::int64_t kOrigin = 5'000'000'000;
const CompositionClock kClock{kOrigin, kQpcFrequency, 30};

TEST(FrameDropPolicyTest, TickTimesDoNotAccumulateRoundingError) {
    EXPECT_EQ(kClock.tick_time(0), kOrigin);
    EXPECT_EQ(kClock.tick_time(1), kOrigin + 333'333);
    EXPECT_EQ(kClock.tick_time(3), kOrigin + kQpcFrequency / 10);
    // 1 時間後（108000 周期）もちょうど 3600 秒。
    EXPECT_EQ(kClock.tick_time(108'000), kOrigin + 3600 * kQpcFrequency);
}

TEST(FrameDropPolicyTest, WaitsUntilTheNextTick) {
    const auto tick = FrameDropPolicy::plan_tick(kClock, 1, kClock.tick_time(1) - 1);
    EXPECT_EQ(tick, (CompositionTick{std::nullopt, 0, 1}));
}

TEST(FrameDropPolicyTest, ComposesTheDueTickOnTime) {
    const auto tick = FrameDropPolicy::plan_tick(kClock, 1, kClock.tick_time(1) + 10);
    EXPECT_EQ(tick, (CompositionTick{1, 0, 2}));
}

TEST(FrameDropPolicyTest, SkipsLateTicksAndComposesOnlyTheNewest) {
    // 周期 1 を待っていたが、周期 4 の少し後に起きた。周期 1〜3 は飛ばす。
    const auto tick = FrameDropPolicy::plan_tick(kClock, 1, kClock.tick_time(4) + 100);
    EXPECT_EQ(tick, (CompositionTick{4, 3, 5}));
}

TEST(FrameDropPolicyTest, DueTickIsExactAtTickBoundaries) {
    for (std::int64_t index = 1; index < 200; ++index) {
        const auto at = FrameDropPolicy::plan_tick(kClock, 1, kClock.tick_time(index));
        ASSERT_EQ(at.compose_index, index);
        const auto before = FrameDropPolicy::plan_tick(kClock, 1, kClock.tick_time(index) - 1);
        ASSERT_EQ(before.compose_index, index == 1 ? std::nullopt : std::optional{index - 1});
    }
}

TEST(FrameDropPolicyTest, EncoderQueueHoldsTwoFrames) {
    EXPECT_TRUE(FrameDropPolicy::admit_encoder_frame(0));
    EXPECT_TRUE(FrameDropPolicy::admit_encoder_frame(1));
    EXPECT_FALSE(FrameDropPolicy::admit_encoder_frame(2));
}

TEST(FrameDropPolicyTest, RecordingStallsAfterFourSecondsOfBacklog) {
    EXPECT_FALSE(FrameDropPolicy::recording_stalled(4 * kVideoTimescale));
    EXPECT_TRUE(FrameDropPolicy::recording_stalled(4 * kVideoTimescale + 1));
}

TEST(FrameDropPolicyTest, PublisherDropsUntilNextIdrAfterBufferFull) {
    EXPECT_EQ(FrameDropPolicy::decide_publish(false, false, false), (PublishDecision{true, false}));
    // バッファがいっぱいになったら捨て、IDR を待つ。
    EXPECT_EQ(FrameDropPolicy::decide_publish(false, false, true), (PublishDecision{false, true}));
    // 空いても、途中のフレームは送らない。
    EXPECT_EQ(FrameDropPolicy::decide_publish(true, false, false), (PublishDecision{false, true}));
    // IDR でも、いっぱいなら捨てる。
    EXPECT_EQ(FrameDropPolicy::decide_publish(true, true, true), (PublishDecision{false, true}));
    // 空いていて IDR なら、そこから送り直す。
    EXPECT_EQ(FrameDropPolicy::decide_publish(true, true, false), (PublishDecision{true, false}));
}

}  // namespace
}  // namespace vocroz::video
