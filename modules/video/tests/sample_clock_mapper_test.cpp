// SPDX-License-Identifier: AGPL-3.0-only
//
// QPC からサンプル位置への写像（SampleClockMapper、fit_clock_map）の単体テスト。

#include "vocroz/video/sample_clock_mapper.h"

#include <cmath>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

namespace vocroz::video {
namespace {

// Windows の一般的な QPC の周波数（10 MHz）。
constexpr std::int64_t kQpcFrequency = 10'000'000;
constexpr double kSampleRate = 48000.0;
// 数か月動かした PC の QPC の値。2 乗すると double の精度を超える大きさで、桁落ちを確かめる。
constexpr std::int64_t kLargeQpc = 100'000'000'000'000;

// 128 フレームのブロックごとの組。drift_ppm はオーディオデバイスの水晶の QPC からのずれ、
// jitter_ticks はブロックの処理の始めの揺れ（交互に前後する）。
std::vector<ClockPoint> blocks(int count, double drift_ppm, std::int64_t jitter_ticks = 0,
                               std::int64_t start_sample = 0) {
    constexpr std::int64_t kBlock = 128;
    const double ticks_per_sample =
        static_cast<double>(kQpcFrequency) / (kSampleRate * (1.0 + drift_ppm * 1e-6));
    std::vector<ClockPoint> points;
    for (int i = 0; i < count; ++i) {
        const std::int64_t sample = start_sample + i * kBlock;
        const auto ideal = static_cast<std::int64_t>(
            std::llround(static_cast<double>(sample - start_sample) * ticks_per_sample));
        const std::int64_t jitter = (i % 2 == 0) ? jitter_ticks : -jitter_ticks;
        points.push_back(ClockPoint{kLargeQpc + ideal + jitter, sample});
    }
    return points;
}

TEST(SampleClockMapperTest, FitNeedsTwoDistinctPoints) {
    EXPECT_EQ(fit_clock_map({}), std::nullopt);
    const std::vector<ClockPoint> one{{kLargeQpc, 0}};
    EXPECT_EQ(fit_clock_map(one), std::nullopt);
    const std::vector<ClockPoint> same_qpc{{kLargeQpc, 0}, {kLargeQpc, 128}};
    EXPECT_EQ(fit_clock_map(same_qpc), std::nullopt);
}

TEST(SampleClockMapperTest, FitRecoversRateWithoutPrecisionLossOnLargeQpc) {
    const auto points = blocks(400, 0.0);
    const auto map = fit_clock_map(points);
    ASSERT_TRUE(map);
    EXPECT_NEAR(map->slope * static_cast<double>(kQpcFrequency), kSampleRate, 1e-3);
    // 1 秒後の位置が 48000 サンプルに写る。
    EXPECT_NEAR(static_cast<double>(map->to_sample_position(kLargeQpc + kQpcFrequency)),
                kSampleRate, 1.0);
}

TEST(SampleClockMapperTest, SlopeAbsorbsDrift) {
    // 水晶が 100 ppm 速いと、QPC の 1 秒で 48004.8 サンプル進む。
    const auto map = fit_clock_map(blocks(400, 100.0));
    ASSERT_TRUE(map);
    EXPECT_NEAR(map->slope * static_cast<double>(kQpcFrequency), kSampleRate * 1.0001, 0.05);
}

TEST(SampleClockMapperTest, LeastSquaresAveragesOutJitter) {
    // 0.5 ms（5000 刻み）の揺れがあっても、写像のずれは 1 サンプル程度に収まる。
    const auto map = fit_clock_map(blocks(400, 0.0, 5000));
    ASSERT_TRUE(map);
    const auto ideal = blocks(400, 0.0);
    for (const auto& p : {ideal.front(), ideal[200], ideal.back()}) {
        EXPECT_NEAR(static_cast<double>(map->to_sample_position(p.qpc)),
                    static_cast<double>(p.sample_position), 2.0);
    }
}

TEST(SampleClockMapperTest, MapperKeepsOnlyTheLastTwoSeconds) {
    SampleClockMapper mapper{kQpcFrequency};
    EXPECT_EQ(mapper.to_sample_position(kLargeQpc), std::nullopt);
    // 128 フレームのブロックは 2.67 ms。4 秒分を足す。
    for (const auto& p : blocks(1500, 0.0)) {
        mapper.add(p);
    }
    const std::size_t two_seconds = 2 * 48000 / 128 + 1;
    EXPECT_LE(mapper.size(), two_seconds);
    EXPECT_GE(mapper.size(), two_seconds - 1);
    ASSERT_TRUE(mapper.mapping());
}

TEST(SampleClockMapperTest, MapperFollowsDriftChange) {
    SampleClockMapper mapper{kQpcFrequency};
    for (const auto& p : blocks(1000, 0.0)) {
        mapper.add(p);
    }
    // 途中からデバイスを替えたように 200 ppm ずれ始めても、2 秒の窓で新しい傾きに追い付く。
    const auto last = blocks(1000, 0.0).back();
    const double ticks_per_sample = static_cast<double>(kQpcFrequency) / (kSampleRate * 1.0002);
    for (int i = 1; i <= 1000; ++i) {
        const std::int64_t samples = std::int64_t{128} * i;
        mapper.add(
            ClockPoint{last.qpc + std::llround(static_cast<double>(samples) * ticks_per_sample),
                       last.sample_position + samples});
    }
    const auto map = mapper.mapping();
    ASSERT_TRUE(map);
    EXPECT_NEAR(map->slope * static_cast<double>(kQpcFrequency), kSampleRate * 1.0002, 0.05);
}

TEST(SampleClockMapperTest, MapperStartsOverWhenTheClockGoesBack) {
    SampleClockMapper mapper{kQpcFrequency};
    for (const auto& p : blocks(100, 0.0, 0, 1'000'000)) {
        mapper.add(p);
    }
    ASSERT_EQ(mapper.size(), 100U);
    // pa-engine が起動し直し、サンプル位置が 0 から数え直された。
    mapper.add(ClockPoint{kLargeQpc + kQpcFrequency, 0});
    EXPECT_EQ(mapper.size(), 1U);
    EXPECT_EQ(mapper.mapping(), std::nullopt);
}

TEST(SampleClockMapperTest, MapperIgnoresRepeatedPoint) {
    SampleClockMapper mapper{kQpcFrequency};
    mapper.add(ClockPoint{kLargeQpc, 0});
    mapper.add(ClockPoint{kLargeQpc, 0});
    EXPECT_EQ(mapper.size(), 1U);
}

}  // namespace
}  // namespace vocroz::video
