// SPDX-License-Identifier: AGPL-3.0-only
//
// H.264 の NAL ユニットの扱い（detail/h264_nal_utils）の単体テスト。

#include "detail/h264_nal_utils.h"

#include <gtest/gtest.h>

#include "support/h264_samples.h"

namespace vocroz::video::detail {
namespace {

TEST(H264NalUtilsTest, SplitsThreeAndFourByteStartCodesAndDropsTrailingZeros) {
    const std::vector<std::uint8_t> bytes{0x00, 0x00, 0x00, 0x01, 0x67, 0x01, 0x00, 0x00, 0x00,
                                          0x01, 0x68, 0x02, 0x00, 0x00, 0x01, 0x65, 0x03};
    const auto nals = split_annexb(bytes);
    ASSERT_EQ(nals.size(), 3U);
    EXPECT_EQ(std::vector<std::uint8_t>(nals[0].begin(), nals[0].end()),
              (std::vector<std::uint8_t>{0x67, 0x01}));
    EXPECT_EQ(nal_type(nals[1]), kNalTypePps);
    EXPECT_EQ(nal_type(nals[2]), kNalTypeIdr);
}

TEST(H264NalUtilsTest, ReturnsNothingWithoutStartCode) {
    const std::vector<std::uint8_t> bytes{0x65, 0x88, 0x00};
    EXPECT_TRUE(split_annexb(bytes).empty());
    EXPECT_TRUE(annexb_to_sample(bytes).empty());
}

TEST(H264NalUtilsTest, SampleKeepsSlicesWithLengthPrefixAndDropsParameterSets) {
    const auto sample = annexb_to_sample(test::idr_annexb(7));
    EXPECT_EQ(sample, (std::vector<std::uint8_t>{0x00, 0x00, 0x00, 0x04, 0x65, 0x88, 0x07, 0x10}));
}

TEST(H264NalUtilsTest, FindsParameterSetsOnlyWhenBothArePresent) {
    const auto sets = find_parameter_sets(test::idr_annexb(1));
    ASSERT_TRUE(sets);
    EXPECT_EQ(sets->sps, test::kTestSps);
    EXPECT_EQ(sets->pps, test::kTestPps);
    EXPECT_FALSE(find_parameter_sets(test::p_annexb(1)));
    // プロファイルとレベルを読めない短い SPS は使わない。
    const std::vector<std::uint8_t> short_sps{0x00, 0x00, 0x01, 0x67, 0x64, 0x00,
                                              0x00, 0x00, 0x01, 0x68, 0xEE};
    EXPECT_FALSE(find_parameter_sets(short_sps));
}

}  // namespace
}  // namespace vocroz::video::detail
