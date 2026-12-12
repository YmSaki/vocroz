// SPDX-License-Identifier: AGPL-3.0-only
//
// fragmented MP4 の書き出し（wire::Fmp4Writer）の単体テスト。書いたバイト列を読み取り
// （read_fmp4_timeline、scan_fmp4）で読み戻し、時刻、長さ、同期サンプルの印、編集リストが
// 書いたとおりであることを確かめる。

#include "wire/fmp4_writer.h"

#include <algorithm>
#include <array>

#include <gtest/gtest.h>

#include "vocroz/video/constants.h"
#include "vocroz/video/fmp4_reader.h"

#include "support/h264_samples.h"
#include "wire/fmp4_boxes.h"

namespace vocroz::video::wire {
namespace {

std::uint32_t read_u32(const std::vector<std::uint8_t>& bytes, std::size_t at) {
    return (std::uint32_t{bytes[at]} << 24) | (std::uint32_t{bytes[at + 1]} << 16) |
           (std::uint32_t{bytes[at + 2]} << 8) | std::uint32_t{bytes[at + 3]};
}

bool contains(const std::vector<std::uint8_t>& bytes, const std::vector<std::uint8_t>& part) {
    return std::search(bytes.begin(), bytes.end(), part.begin(), part.end()) != bytes.end();
}

Fmp4Writer make_writer(std::uint32_t priming) {
    return Fmp4Writer(
        Fmp4VideoTrack{Size{1920, 1080}, detail::ParameterSets{test::kTestSps, test::kTestPps},
                       8'000'000},
        Fmp4AudioTrack{256'000, priming});
}

class Fmp4WriterTest : public ::testing::Test {
protected:
    // 映像 3 枚（IDR、P、P）と音声 2 フレームのフラグメントを 2 つ書いたファイル。
    std::vector<std::uint8_t> write_file(std::uint32_t priming, bool finish) {
        auto writer = make_writer(priming);
        std::vector<std::uint8_t> file = writer.init_segment();
        for (std::uint64_t f = 0; f < 2; ++f) {
            const std::array<Fmp4Sample, 3> video{Fmp4Sample{video_bytes_[0], 1600, true},
                                                  Fmp4Sample{video_bytes_[1], 1600, false},
                                                  Fmp4Sample{video_bytes_[2], 1600, false}};
            const std::array<Fmp4Sample, 2> audio{Fmp4Sample{audio_bytes_, 1024, true},
                                                  Fmp4Sample{audio_bytes_, 1024, true}};
            const auto bytes =
                writer.fragment(Fmp4Run{f * 4800, video}, Fmp4Run{priming + f * 2048, audio});
            file.insert(file.end(), bytes.begin(), bytes.end());
        }
        if (finish) {
            const auto index = writer.finish();
            file.insert(file.end(), index.begin(), index.end());
        }
        EXPECT_EQ(writer.bytes_written(), file.size());
        return file;
    }

    std::array<std::vector<std::uint8_t>, 3> video_bytes_{
        std::vector<std::uint8_t>{0, 0, 0, 2, 0x65, 0x01},
        std::vector<std::uint8_t>{0, 0, 0, 2, 0x41, 0x02},
        std::vector<std::uint8_t>{0, 0, 0, 3, 0x41, 0x03, 0x04}};
    std::vector<std::uint8_t> audio_bytes_{0x21, 0x10, 0x05};
};

TEST_F(Fmp4WriterTest, StartsWithFtypAndMoovAndEndsWithMfra) {
    const auto file = write_file(0, true);
    EXPECT_EQ(read_u32(file, 4), kBoxFtyp);
    const auto ftyp_size = read_u32(file, 0);
    EXPECT_EQ(read_u32(file, ftyp_size + 4), kBoxMoov);
    // mfra の最後の 4 バイト（mfro の欄）は mfra 全体の大きさ。
    const auto mfra_size = read_u32(file, file.size() - 4);
    EXPECT_EQ(read_u32(file, file.size() - mfra_size + 4), kBoxMfra);
    const auto layout = scan_fmp4(file.size(), make_memory_read_at(file));
    ASSERT_TRUE(layout);
    EXPECT_EQ(layout.value(), (Fmp4Layout{file.size(), 2, true}));
}

TEST_F(Fmp4WriterTest, WritesParameterSetsAndAacConfigInSampleEntries) {
    const auto file = write_file(0, false);
    // avcC: 版 1、プロファイル 100、互換性 0、レベル 40、長さの欄 4 バイト、SPS 1 つ。
    EXPECT_TRUE(contains(file, {0x01, 0x64, 0x00, 0x28, 0xFF, 0xE1, 0x00, 0x07}));
    EXPECT_TRUE(contains(file, test::kTestSps));
    EXPECT_TRUE(contains(file, test::kTestPps));
    // High プロファイルの追加の欄（4:2:0、8 ビット）。
    EXPECT_TRUE(contains(file, {0xFD, 0xF8, 0xF8, 0x00}));
    // AudioSpecificConfig（AAC-LC、48 kHz、ステレオ）。
    EXPECT_TRUE(contains(file, {0x05, 0x02, 0x11, 0x90}));
}

TEST_F(Fmp4WriterTest, ReadsBackSampleTimesDurationsAndSyncFlags) {
    const auto file = write_file(1024, true);
    const auto timeline = read_fmp4_timeline(file.size(), make_memory_read_at(file));
    ASSERT_TRUE(timeline);
    const auto* video = timeline.value().find(kFmp4VideoHandler);
    const auto* audio = timeline.value().find(kFmp4SoundHandler);
    ASSERT_NE(video, nullptr);
    ASSERT_NE(audio, nullptr);
    EXPECT_EQ(video->track_id, kVideoTrackId);
    EXPECT_EQ(video->timescale, static_cast<std::uint32_t>(kVideoTimescale));
    EXPECT_EQ(video->media_start, 0);
    ASSERT_EQ(video->samples.size(), 6U);
    for (std::size_t i = 0; i < video->samples.size(); ++i) {
        EXPECT_EQ(video->samples[i].decode_time, i * 1600);
        EXPECT_EQ(video->samples[i].duration, 1600U);
        EXPECT_EQ(video->samples[i].sync, i % 3 == 0);
    }
    EXPECT_EQ(video->samples[2].size, 7U);
    // 音声は編集リストで先頭の遅れを飛ばす。
    EXPECT_EQ(audio->track_id, kAudioTrackId);
    EXPECT_EQ(audio->media_start, 1024);
    ASSERT_EQ(audio->samples.size(), 4U);
    EXPECT_EQ(audio->samples[0].decode_time, 1024U);
    EXPECT_EQ(audio->samples[3].decode_time, 1024U + 3 * 1024);
    EXPECT_TRUE(audio->samples[3].sync);
}

TEST_F(Fmp4WriterTest, OmitsAudioTrackFragmentWhenNoAudio) {
    auto writer = make_writer(0);
    auto file = writer.init_segment();
    const std::array<Fmp4Sample, 1> video{Fmp4Sample{video_bytes_[0], 1600, true}};
    const auto bytes = writer.fragment(Fmp4Run{0, video}, Fmp4Run{0, {}});
    file.insert(file.end(), bytes.begin(), bytes.end());
    const auto timeline = read_fmp4_timeline(file.size(), make_memory_read_at(file));
    ASSERT_TRUE(timeline);
    EXPECT_EQ(timeline.value().find(kFmp4VideoHandler)->samples.size(), 1U);
    EXPECT_TRUE(timeline.value().find(kFmp4SoundHandler)->samples.empty());
}

}  // namespace
}  // namespace vocroz::video::wire
