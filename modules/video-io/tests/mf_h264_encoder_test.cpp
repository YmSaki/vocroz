// SPDX-License-Identifier: AGPL-3.0-only
//
// Media Foundation の H.264 エンコーダーのテスト。WARP のデバイスで合成のフレームの代わりの
// テクスチャを渡し、最初の出力が SPS と PPS を含む IDR であること、タイムスタンプが渡した値の
// まま出てくること、IDR を求めたフレームが IDR になることを確かめる。CI には GPU がないので、
// Windows に付属するソフトウェアのエンコーダーで動く。Media Foundation のない環境
// （メディアの機能のない Windows Server）や、WARP で NV12 に変換できない環境ではスキップする。

#include "win/mf_h264_encoder.h"

#include <cstdint>
#include <memory>
#include <set>
#include <vector>

#include <gtest/gtest.h>
#include <winrt/base.h>

#include "vocroz/video_io/factories.h"

#include "support/texture_writer.h"
#include "win/d3d11_gpu_device.h"

namespace vocroz::video_io {
namespace {

using test::Bgra;
using test::make_solid_frame;
using test::TextureUse;
using video::EncodedVideoFrame;
using video::VideoCanvas;
using video::VideoIoError;

constexpr VideoCanvas kCanvas{640, 360, 30};
constexpr std::int64_t kFrameSamples = 48'000 / 30;

// Annex B のバイト列に、その種類の NAL があるか。
bool has_nal(const std::vector<std::uint8_t>& data, std::uint8_t type) {
    for (std::size_t i = 0; i + 3 < data.size(); ++i) {
        if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1 && (data[i + 3] & 0x1F) == type) {
            return true;
        }
    }
    return false;
}

class MfH264EncoderTest : public ::testing::Test {
protected:
    void SetUp() override {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        auto device = make_d3d11_gpu_device(GpuDriver::kWarp);
        ASSERT_TRUE(device);
        device_ = device.value();
        auto encoder = MfH264Encoder::create(device_, kCanvas, 2'000'000);
        if (!encoder && encoder.error() == VideoIoError::kUnsupported) {
            GTEST_SKIP() << "この環境には H.264 のエンコーダーか NV12 への変換がない";
        }
        ASSERT_TRUE(encoder);
        encoder_ = std::move(encoder).value();
    }

    // 色を変えながら frames 枚を渡し、出てきたものを返す。
    std::vector<EncodedVideoFrame> encode(std::int64_t first, int frames) {
        std::vector<EncodedVideoFrame> out;
        for (int i = 0; i < frames; ++i) {
            const auto shade = static_cast<std::uint8_t>((first + i) * 8 % 256);
            const auto frame =
                make_solid_frame(*device_, {kCanvas.width, kCanvas.height},
                                 Bgra{shade, 64, 255, 255}, TextureUse::kRenderTarget);
            auto encoded = encoder_->encode(frame, (first + i) * kFrameSamples);
            EXPECT_TRUE(encoded);
            if (encoded) {
                for (auto& f : encoded.value()) {
                    out.push_back(std::move(f));
                }
            }
        }
        return out;
    }

    std::shared_ptr<GpuDevice> device_;
    std::unique_ptr<MfH264Encoder> encoder_;
};

TEST_F(MfH264EncoderTest, StartsWithAnIdrCarryingParameterSetsAndKeepsTimestamps) {
    encoder_->request_idr();
    const auto out = encode(0, 30);
    // 低遅延の設定なので、ほとんどのフレームがすぐに出てくる。
    ASSERT_GE(out.size(), 20U);
    EXPECT_TRUE(out.front().idr);
    EXPECT_TRUE(has_nal(out.front().data, 7));  // SPS
    EXPECT_TRUE(has_nal(out.front().data, 8));  // PPS
    EXPECT_TRUE(has_nal(out.front().data, 5));  // IDR のスライス
    EXPECT_EQ(out.front().timestamp, 0);
    // B フレームがないので、出てくる順が表示の順で、タイムスタンプは渡した値のまま増える。
    for (std::size_t i = 1; i < out.size(); ++i) {
        EXPECT_GT(out[i].timestamp, out[i - 1].timestamp);
        EXPECT_EQ(out[i].timestamp % kFrameSamples, 0);
    }
}

TEST_F(MfH264EncoderTest, MakesTheRequestedFrameAnIdr) {
    encoder_->request_idr();
    (void)encode(0, 10);
    encoder_->request_idr();
    auto out = encode(10, 1);
    const auto rest = encode(11, 10);
    out.insert(out.end(), rest.begin(), rest.end());
    bool found = false;
    for (const auto& frame : out) {
        if (frame.timestamp == 10 * kFrameSamples) {
            found = true;
            EXPECT_TRUE(frame.idr);
            EXPECT_TRUE(has_nal(frame.data, 5));
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(MfH264EncoderTest, RejectsFramesThatAreNotGpuTextures) {
    const video::FrameRef empty{nullptr, {kCanvas.width, kCanvas.height}, 0};
    const auto encoded = encoder_->encode(empty, 0);
    ASSERT_FALSE(encoded);
    EXPECT_EQ(encoded.error(), VideoIoError::kEncodeFailed);
}

TEST(MfH264EncoderFactoryTest, ReturnsAnEncoderOrReportsWhyNot) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    auto device = make_d3d11_gpu_device(GpuDriver::kWarp);
    ASSERT_TRUE(device);
    const auto encoder = make_mf_h264_encoder(device.value(), kCanvas, 2'000'000);
    if (!encoder) {
        EXPECT_EQ(encoder.error(), VideoIoError::kUnsupported);
    }
}

}  // namespace
}  // namespace vocroz::video_io
