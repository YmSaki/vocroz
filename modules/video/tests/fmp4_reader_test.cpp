// SPDX-License-Identifier: AGPL-3.0-only
//
// fragmented MP4 の読み取り（scan_fmp4、read_fmp4_timeline）の単体テスト。異常終了で書きかけに
// なったファイルと、壊れたファイルを入力にして、再生できる部分の長さを確かめる。

#include "vocroz/video/fmp4_reader.h"

#include <array>

#include <gtest/gtest.h>

#include "support/h264_samples.h"
#include "wire/fmp4_boxes.h"
#include "wire/fmp4_writer.h"

namespace vocroz::video {
namespace {

using wire::Fmp4Run;
using wire::Fmp4Sample;

std::size_t get_u32(const std::vector<std::uint8_t>& bytes, std::size_t at) {
    return (std::size_t{bytes[at]} << 24) | (std::size_t{bytes[at + 1]} << 16) |
           (std::size_t{bytes[at + 2]} << 8) | std::size_t{bytes[at + 3]};
}

void put_u32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t v) {
    bytes[at] = static_cast<std::uint8_t>(v >> 24);
    bytes[at + 1] = static_cast<std::uint8_t>(v >> 16);
    bytes[at + 2] = static_cast<std::uint8_t>(v >> 8);
    bytes[at + 3] = static_cast<std::uint8_t>(v);
}

// 頭と 3 つのフラグメントのファイル。boundaries に各単位の終わりの位置を入れる。
std::vector<std::uint8_t> make_file(std::vector<std::size_t>& boundaries) {
    wire::Fmp4Writer writer(
        wire::Fmp4VideoTrack{Size{1280, 720}, detail::ParameterSets{test::kTestSps, test::kTestPps},
                             4'000'000},
        wire::Fmp4AudioTrack{256'000, 0});
    auto file = writer.init_segment();
    boundaries.push_back(file.size());
    const std::vector<std::uint8_t> idr{0, 0, 0, 3, 0x65, 0x01, 0x02};
    const std::vector<std::uint8_t> p{0, 0, 0, 2, 0x41, 0x03};
    const std::vector<std::uint8_t> aac(40, 0x21);
    for (std::uint64_t f = 0; f < 3; ++f) {
        const std::array<Fmp4Sample, 2> video{Fmp4Sample{idr, 1600, true},
                                              Fmp4Sample{p, 1600, false}};
        const std::array<Fmp4Sample, 3> audio{
            Fmp4Sample{aac, 1024, true}, Fmp4Sample{aac, 1024, true}, Fmp4Sample{aac, 1024, true}};
        const auto bytes = writer.fragment(Fmp4Run{f * 3200, video}, Fmp4Run{f * 3072, audio});
        file.insert(file.end(), bytes.begin(), bytes.end());
        boundaries.push_back(file.size());
    }
    return file;
}

TEST(Fmp4ReaderTest, CountsOnlyCompleteFragmentsAtEveryTruncationPoint) {
    std::vector<std::size_t> boundaries;
    const auto file = make_file(boundaries);
    // どの長さで切れても、残せる長さはその手前の最後の単位（頭かフラグメント）の終わり。
    for (std::size_t length = boundaries.front(); length <= file.size(); ++length) {
        const std::span<const std::uint8_t> prefix(file.data(), length);
        const auto layout = scan_fmp4(length, make_memory_read_at(prefix));
        ASSERT_TRUE(layout) << length;
        std::size_t expected = boundaries.front();
        std::size_t fragments = 0;
        for (std::size_t i = 1; i < boundaries.size(); ++i) {
            if (boundaries[i] <= length) {
                expected = boundaries[i];
                fragments = i;
            }
        }
        EXPECT_EQ(layout.value().complete_bytes, expected) << length;
        EXPECT_EQ(layout.value().fragments, fragments) << length;
        EXPECT_FALSE(layout.value().finished);
    }
}

TEST(Fmp4ReaderTest, RejectsFilesWithoutCompleteInitSegment) {
    std::vector<std::size_t> boundaries;
    const auto file = make_file(boundaries);
    for (const std::size_t length :
         {std::size_t{0}, std::size_t{7}, std::size_t{30}, boundaries.front() - 1}) {
        const std::span<const std::uint8_t> prefix(file.data(), length);
        EXPECT_EQ(scan_fmp4(length, make_memory_read_at(prefix)).error(),
                  Fmp4ReadError::kNoInitSegment)
            << length;
    }
    auto not_mp4 = file;
    not_mp4[4] = 'x';
    EXPECT_EQ(scan_fmp4(not_mp4.size(), make_memory_read_at(not_mp4)).error(),
              Fmp4ReadError::kNoInitSegment);
}

TEST(Fmp4ReaderTest, RejectsMoovWithBrokenNesting) {
    std::vector<std::size_t> boundaries;
    auto file = make_file(boundaries);
    const std::size_t ftyp = get_u32(file, 0);
    // moov の最初の子（mvhd）の大きさを moov より大きくする。
    put_u32(file, ftyp + 8, 0x00FFFFFF);
    EXPECT_EQ(scan_fmp4(file.size(), make_memory_read_at(file)).error(), Fmp4ReadError::kMalformed);
}

TEST(Fmp4ReaderTest, StopsAtFragmentWhoseSamplesPointOutsideMdat) {
    std::vector<std::size_t> boundaries;
    auto file = make_file(boundaries);
    // 2 つ目のフラグメントの mdat を短く書き換える（サンプルがはみ出す）。後ろは読まない。
    const std::size_t moof = boundaries[1];
    const std::size_t moof_size = get_u32(file, moof);
    const std::size_t mdat = moof + moof_size;
    const std::size_t mdat_size = boundaries[2] - mdat;
    put_u32(file, mdat, static_cast<std::uint32_t>(mdat_size - 10));
    const auto layout = scan_fmp4(file.size(), make_memory_read_at(file));
    ASSERT_TRUE(layout);
    EXPECT_EQ(layout.value().complete_bytes, boundaries[1]);
    EXPECT_EQ(layout.value().fragments, 1U);
}

TEST(Fmp4ReaderTest, StopsAtGarbageAfterFragments) {
    std::vector<std::size_t> boundaries;
    auto file = make_file(boundaries);
    const std::array<std::uint8_t, 12> garbage{0, 0, 0, 12, 'j', 'u', 'n', 'k', 1, 2, 3, 4};
    file.insert(file.end(), garbage.begin(), garbage.end());
    const auto layout = scan_fmp4(file.size(), make_memory_read_at(file));
    ASSERT_TRUE(layout);
    EXPECT_EQ(layout.value().complete_bytes, boundaries.back());
}

TEST(Fmp4ReaderTest, ReportsReadFailure) {
    std::vector<std::size_t> boundaries;
    const auto file = make_file(boundaries);
    const Fmp4ReadAt failing = [](std::uint64_t, std::span<std::uint8_t>) { return false; };
    EXPECT_EQ(scan_fmp4(file.size(), failing).error(), Fmp4ReadError::kReadFailed);
}

TEST(Fmp4ReaderTest, TimelineContinuesDecodeTimesAcrossFragments) {
    std::vector<std::size_t> boundaries;
    const auto file = make_file(boundaries);
    const auto timeline = read_fmp4_timeline(file.size(), make_memory_read_at(file));
    ASSERT_TRUE(timeline);
    const auto* video = timeline.value().find(kFmp4VideoHandler);
    ASSERT_NE(video, nullptr);
    ASSERT_EQ(video->samples.size(), 6U);
    EXPECT_EQ(video->samples[5].decode_time, 8000U);
    EXPECT_EQ(timeline.value().find(kFmp4SoundHandler)->samples.size(), 9U);
    EXPECT_EQ(timeline.value().find(0x12345678), nullptr);
}

TEST(Fmp4ReaderTest, MemoryReadAtAcceptsEmptyReadsInsideTheBytes) {
    const std::vector<std::uint8_t> bytes{1, 2, 3};
    const auto read_at = make_memory_read_at(bytes);
    EXPECT_TRUE(read_at(0, {}));
    EXPECT_TRUE(read_at(3, {}));
    EXPECT_FALSE(read_at(4, {}));
    // 何もない入力からの 0 バイトの読み取りも、ポインターに触れずに成功する。
    EXPECT_TRUE(make_memory_read_at({})(0, {}));
}

}  // namespace
}  // namespace vocroz::video
