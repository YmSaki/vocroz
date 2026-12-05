// SPDX-License-Identifier: AGPL-3.0-only
//
// 直近の区間の遅着と欠損の割合の算出のテスト。

#include "vocroz/transport/playout_counters.h"

#include <gtest/gtest.h>

namespace vocroz::transport {
namespace {

PlayoutCounters counters(std::uint64_t decoded, std::uint64_t concealed, std::uint64_t late,
                         std::uint64_t overflow) {
    return PlayoutCounters{.frames_decoded = decoded,
                           .frames_concealed = concealed,
                           .frames_late = late,
                           .frames_dropped_overflow = overflow};
}

TEST(PlayoutCountersTest, NoPlayedFramesGivesNoRatios) {
    EXPECT_EQ(playout_loss_ratios({}, {}), PlayoutLossRatios{});
    // 前の区間から再生が進んでいない（溜めている間）ときも 0 除算にせず、値なしにする。
    const auto same = counters(100, 5, 2, 0);
    EXPECT_EQ(playout_loss_ratios(same, same), PlayoutLossRatios{});
}

TEST(PlayoutCountersTest, CleanIntervalGivesZeroRatios) {
    EXPECT_EQ(playout_loss_ratios(counters(100, 0, 0, 0), counters(300, 0, 0, 0)),
              (PlayoutLossRatios{.late = 0.0, .loss = 0.0}));
}

TEST(PlayoutCountersTest, ConcealmentWithoutLateFramesIsLoss) {
    // 区間に 200 フレーム再生し、うち 20 を PLC で補った。遅れて届いたものはない。
    const auto ratios = playout_loss_ratios(counters(0, 0, 0, 0), counters(180, 20, 0, 0));
    EXPECT_DOUBLE_EQ(*ratios.late, 0.0);
    EXPECT_DOUBLE_EQ(*ratios.loss, 0.1);
}

TEST(PlayoutCountersTest, LateFramesExplainTheirConcealment) {
    // 補った 20 のうち 15 はあとから届いて捨てた（遅着）。届かなかったのは 5。
    // 上限を超えて捨てた 5 も遅着の側に数える。
    const auto ratios = playout_loss_ratios(counters(1000, 10, 3, 1), counters(1180, 30, 13, 6));
    EXPECT_DOUBLE_EQ(*ratios.late, 0.075);
    EXPECT_DOUBLE_EQ(*ratios.loss, 0.025);
}

TEST(PlayoutCountersTest, MoreLateThanConcealedGivesNoLoss) {
    const auto ratios = playout_loss_ratios({}, counters(90, 10, 15, 0));
    EXPECT_DOUBLE_EQ(*ratios.late, 0.15);
    EXPECT_DOUBLE_EQ(*ratios.loss, 0.0);
}

TEST(PlayoutCountersTest, RatiosAreCappedAtOne) {
    // 停滞のあとにまとめて届いて大量に捨てても、割合は 1 を超えない。
    const auto ratios = playout_loss_ratios({}, counters(10, 0, 0, 50));
    EXPECT_DOUBLE_EQ(*ratios.late, 1.0);
    EXPECT_DOUBLE_EQ(*ratios.loss, 0.0);
}

TEST(PlayoutCountersTest, CounterResetUsesCurrentValuesAsTheInterval) {
    // ストリームを作り直してカウンターが 0 から数え直された。
    // 差分を取ると巨大な値になるので、作り直してからの値をそのまま区間の値にする。
    const auto ratios = playout_loss_ratios(counters(5000, 300, 100, 10), counters(90, 10, 0, 0));
    EXPECT_DOUBLE_EQ(*ratios.late, 0.0);
    EXPECT_DOUBLE_EQ(*ratios.loss, 0.1);
}

}  // namespace
}  // namespace vocroz::transport
