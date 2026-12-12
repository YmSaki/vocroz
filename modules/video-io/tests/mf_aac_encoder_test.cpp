// SPDX-License-Identifier: AGPL-3.0-only
//
// Media Foundation の AAC エンコーダーのテスト。1 秒の正弦波を渡し、1024 サンプルのフレームが
// 隙間なく並び、最初のフレームが先頭の遅れ（priming）の分だけ前から始まることを確かめる。
// Media Foundation のない環境ではスキップする。

#include "win/mf_aac_encoder.h"

#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

#include <gtest/gtest.h>
#include <winrt/base.h>

#include "vocroz/video_io/factories.h"

namespace vocroz::video_io {
namespace {

using video::EncodedAudioFrame;
using video::VideoIoError;

constexpr std::int64_t kStart = 96'000;
constexpr std::size_t kBlockFrames = 480;

class MfAacEncoderTest : public ::testing::Test {
protected:
    void SetUp() override {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        auto encoder = MfAacEncoder::create(256'000);
        if (!encoder && encoder.error() == VideoIoError::kUnsupported) {
            GTEST_SKIP() << "この環境には AAC のエンコーダーがない";
        }
        ASSERT_TRUE(encoder);
        encoder_ = std::move(encoder).value();
    }

    std::unique_ptr<MfAacEncoder> encoder_;
};

TEST_F(MfAacEncoderTest, PicksTheHighestBitrateNotAboveTheRequest) {
    EXPECT_GT(encoder_->bitrate(), 0U);
    EXPECT_LE(encoder_->bitrate(), 256'000U);
}

TEST_F(MfAacEncoderTest, EmitsContiguousFramesStartingBeforeTheFirstSample) {
    std::vector<EncodedAudioFrame> out;
    std::vector<float> block(kBlockFrames * 2);
    for (std::size_t b = 0; b < 100; ++b) {
        for (std::size_t i = 0; i < kBlockFrames; ++i) {
            const double t = static_cast<double>(b * kBlockFrames + i) / 48'000.0;
            const auto v = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 440.0 * t));
            block[i * 2] = v;
            block[i * 2 + 1] = v;
        }
        auto encoded =
            encoder_->encode(block, kStart + static_cast<std::int64_t>(b * kBlockFrames));
        ASSERT_TRUE(encoded);
        out.insert(out.end(), encoded.value().begin(), encoded.value().end());
    }
    // 48000 サンプルを渡したので、エンコーダーが中に持つ分を除いて約 46 フレーム。
    ASSERT_GE(out.size(), 40U);
    EXPECT_LE(out.size(), 48U);
    EXPECT_EQ(out.front().timestamp,
              kStart - static_cast<std::int64_t>(encoder_->priming_samples()));
    for (std::size_t i = 0; i < out.size(); ++i) {
        EXPECT_EQ(out[i].duration, 1024U);
        EXPECT_FALSE(out[i].data.empty());
        if (i > 0) {
            EXPECT_EQ(out[i].timestamp, out[i - 1].timestamp + 1024);
        }
    }
}

TEST(MfAacEncoderFactoryTest, ReturnsAnEncoderOrReportsWhyNot) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    const auto encoder = make_mf_aac_encoder(256'000);
    if (!encoder) {
        EXPECT_EQ(encoder.error(), VideoIoError::kUnsupported);
    } else {
        EXPECT_EQ(encoder.value()->priming_samples(), 1024U);
    }
}

}  // namespace
}  // namespace vocroz::video_io
