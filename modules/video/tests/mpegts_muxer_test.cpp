// SPDX-License-Identifier: AGPL-3.0-only
//
// MPEG-TS の多重化（src/wire/mpegts_muxer）のテスト。組み立てたバイト列をテスト用の読み取りで
// 読み戻し、受信側が読む形（パケット、PSI、PES、PTS、PCR、ADTS）になっているかを確かめる。

#include "wire/mpegts_muxer.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "support/h264_samples.h"
#include "support/mpegts_reader.h"

namespace vocroz::video::wire {
namespace {

constexpr std::array<std::uint16_t, 2> kPsiPids{kTsPatPid, kTsPmtPid};

test::ReadTs read(const std::vector<std::uint8_t>& bytes) {
    return test::read_ts(bytes, kPsiPids);
}

std::vector<test::ReadPes> pes_of(const test::ReadTs& ts, std::uint16_t pid) {
    std::vector<test::ReadPes> out;
    std::copy_if(ts.pes.begin(), ts.pes.end(), std::back_inserter(out),
                 [pid](const test::ReadPes& p) { return p.pid == pid; });
    return out;
}

bool contains(const std::vector<std::uint8_t>& haystack, const std::vector<std::uint8_t>& needle) {
    return std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end()) !=
           haystack.end();
}

std::size_t count_of(const std::vector<std::uint8_t>& haystack,
                     const std::vector<std::uint8_t>& needle) {
    std::size_t count = 0;
    auto it = haystack.begin();
    while ((it = std::search(it, haystack.end(), needle.begin(), needle.end())) != haystack.end()) {
        ++count;
        ++it;
    }
    return count;
}

TEST(MpegCrc32Test, MatchesTheCommonPatSection) {
    // 番組 1、PMT の PID 0x1000 の PAT（配信ソフトがよく出すもの）の CRC。
    const std::vector<std::uint8_t> section{0x00, 0xB0, 0x0D, 0x00, 0x01, 0xC1,
                                            0x00, 0x00, 0x00, 0x01, 0xF0, 0x00};
    EXPECT_EQ(mpeg_crc32(section), 0x2AB104B2U);
}

TEST(MpegTsMuxerTest, IdrFrameStartsWithPatAndPmt) {
    MpegTsMuxer muxer;
    std::vector<std::uint8_t> out;
    ASSERT_TRUE(muxer.write_video(test::idr_annexb(1), 90000, true, out));
    ASSERT_EQ(out.size() % kTsPacketBytes, 0U);
    // 先頭のパケットは PAT、次は PMT。
    EXPECT_EQ(out[1] & 0x1F, 0);
    EXPECT_EQ(out[2], 0);
    EXPECT_EQ(((out[kTsPacketBytes + 1] & 0x1F) << 8) | out[kTsPacketBytes + 2], kTsPmtPid);

    const auto ts = read(out);
    EXPECT_TRUE(ts.errors.empty());
    const std::vector<std::uint8_t> expected_pat{0x00, 0xB0, 0x0D, 0x00, 0x01, 0xC1, 0x00, 0x00,
                                                 0x00, 0x01, 0xF0, 0x00, 0x2A, 0xB1, 0x04, 0xB2};
    EXPECT_EQ(ts.psi_sections.at(kTsPatPid), expected_pat);
    // PMT: PCR は映像の PID、ストリームは H.264 と ADTS の AAC。CRC は中身と合う。
    const auto& pmt = ts.psi_sections.at(kTsPmtPid);
    ASSERT_EQ(pmt.size(), 3U + 23U);
    EXPECT_EQ(((pmt[8] & 0x1F) << 8) | pmt[9], kTsVideoPid);
    EXPECT_EQ(pmt[12], kTsStreamTypeH264);
    EXPECT_EQ(((pmt[13] & 0x1F) << 8) | pmt[14], kTsVideoPid);
    EXPECT_EQ(pmt[17], kTsStreamTypeAdtsAac);
    EXPECT_EQ(((pmt[18] & 0x1F) << 8) | pmt[19], kTsAudioPid);
    EXPECT_EQ(mpeg_crc32(pmt), 0U);  // CRC を含めた CRC は 0 になる
}

TEST(MpegTsMuxerTest, VideoPesCarriesPtsPcrAndAccessUnitDelimiter) {
    MpegTsMuxer muxer;
    std::vector<std::uint8_t> out;
    ASSERT_TRUE(muxer.write_video(test::idr_annexb(1), 123456, true, out));
    ASSERT_TRUE(muxer.write_video(test::p_annexb(2), 126456, false, out));
    const auto ts = read(out);
    ASSERT_TRUE(ts.errors.empty());
    const auto video = pes_of(ts, kTsVideoPid);
    ASSERT_EQ(video.size(), 2U);
    EXPECT_EQ(video[0].stream_id, kTsVideoStreamId);
    EXPECT_EQ(video[0].pts, 123456U);
    EXPECT_EQ(video[0].pcr, 123456U - kTsPcrLead);
    EXPECT_TRUE(video[0].random_access);
    EXPECT_EQ(video[1].pts, 126456U);
    EXPECT_EQ(video[1].pcr, 126456U - kTsPcrLead);
    EXPECT_FALSE(video[1].random_access);
    // 区切りは先頭に 1 つだけ（エンコーダーの出した区切りは重ねない）。
    const std::vector<std::uint8_t> aud{0x00, 0x00, 0x00, 0x01, 0x09, 0xF0};
    EXPECT_TRUE(std::equal(aud.begin(), aud.end(), video[0].payload.begin()));
    EXPECT_EQ(count_of(video[0].payload, {0x09, 0xF0}), 1U);
    EXPECT_TRUE(std::equal(aud.begin(), aud.end(), video[1].payload.begin()));
    EXPECT_TRUE(contains(video[1].payload, test::p_annexb(2)));
    // P フレームの前には PAT と PMT を置かない。
    EXPECT_EQ(ts.psi_packets.at(kTsPatPid), 1U);
}

TEST(MpegTsMuxerTest, AddsRememberedParameterSetsToIdrWithoutThem) {
    MpegTsMuxer muxer;
    std::vector<std::uint8_t> out;
    ASSERT_TRUE(muxer.write_video(test::idr_annexb(1), 0, true, out));
    out.clear();
    // SPS と PPS のない IDR のスライスだけのフレーム。
    const std::vector<std::uint8_t> bare_idr{0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x07};
    ASSERT_TRUE(muxer.write_video(bare_idr, 90000, true, out));
    const auto video = pes_of(read(out), kTsVideoPid);
    ASSERT_EQ(video.size(), 1U);
    EXPECT_TRUE(contains(video[0].payload, test::kTestSps));
    EXPECT_TRUE(contains(video[0].payload, test::kTestPps));
    EXPECT_TRUE(contains(video[0].payload, {0x65, 0x88, 0x07}));
}

TEST(MpegTsMuxerTest, RejectsIdrBeforeAnyParameterSets) {
    MpegTsMuxer muxer;
    std::vector<std::uint8_t> out;
    const std::vector<std::uint8_t> bare_idr{0x00, 0x00, 0x00, 0x01, 0x65, 0x88, 0x07};
    EXPECT_FALSE(muxer.write_video(bare_idr, 0, true, out));
    EXPECT_FALSE(muxer.write_video({}, 0, false, out));
    EXPECT_TRUE(out.empty());
}

TEST(MpegTsMuxerTest, AudioIsAdtsInItsOwnPes) {
    MpegTsMuxer muxer;
    std::vector<std::uint8_t> out;
    const std::vector<std::uint8_t> aac(300, 0x5A);
    ASSERT_TRUE(muxer.write_audio(aac, 1920, out));
    const auto ts = read(out);
    ASSERT_TRUE(ts.errors.empty());
    const auto audio = pes_of(ts, kTsAudioPid);
    ASSERT_EQ(audio.size(), 1U);
    EXPECT_EQ(audio[0].stream_id, kTsAudioStreamId);
    EXPECT_EQ(audio[0].pts, 1920U);
    EXPECT_FALSE(audio[0].pcr.has_value());
    const auto& adts = audio[0].payload;
    ASSERT_EQ(adts.size(), kAdtsHeaderBytes + aac.size());
    EXPECT_EQ(adts[0], 0xFF);
    EXPECT_EQ(adts[1], 0xF1);
    EXPECT_EQ((adts[2] >> 6) & 0x03, 1);                     // AAC-LC
    EXPECT_EQ((adts[2] >> 2) & 0x0F, 3);                     // 48 kHz
    EXPECT_EQ(((adts[2] & 0x01) << 2) | (adts[3] >> 6), 2);  // ステレオ
    const std::size_t frame_length = (static_cast<std::size_t>(adts[3] & 0x03) << 11) |
                                     (static_cast<std::size_t>(adts[4]) << 3) | (adts[5] >> 5);
    EXPECT_EQ(frame_length, adts.size());
    EXPECT_TRUE(std::equal(aac.begin(), aac.end(), adts.begin() + kAdtsHeaderBytes));
}

TEST(MpegTsMuxerTest, RejectsAudioThatDoesNotFitAdts) {
    MpegTsMuxer muxer;
    std::vector<std::uint8_t> out;
    EXPECT_FALSE(muxer.write_audio({}, 0, out));
    const std::vector<std::uint8_t> too_large(kMaxAdtsFrameBytes, 0);
    EXPECT_FALSE(muxer.write_audio(too_large, 0, out));
    EXPECT_TRUE(out.empty());
}

TEST(MpegTsMuxerTest, LargeFramesSpanPacketsWithContinuousCounters) {
    MpegTsMuxer muxer;
    std::vector<std::uint8_t> out;
    // 多くのパケットにまたがり、カウンターが 16 を超えて一周する大きさ。
    auto frame = test::idr_annexb(1);
    frame.resize(frame.size() + 5000, 0x11);
    ASSERT_TRUE(muxer.write_video(frame, 0, true, out));
    for (int i = 0; i < 40; ++i) {
        const std::vector<std::uint8_t> aac(static_cast<std::size_t>(181 + i),
                                            0x22);  // 詰め物の長さを 1 バイトずつ変える
        ASSERT_TRUE(muxer.write_audio(aac, 1920U * static_cast<unsigned>(i), out));
    }
    ASSERT_TRUE(muxer.write_video(test::p_annexb(2), 3000, false, out));
    const auto ts = read(out);
    EXPECT_TRUE(ts.errors.empty());
    const auto video = pes_of(ts, kTsVideoPid);
    ASSERT_EQ(video.size(), 2U);
    EXPECT_GE(video[0].payload.size(), frame.size());
    EXPECT_EQ(pes_of(ts, kTsAudioPid).size(), 40U);
}

TEST(MpegTsMuxerTest, TimestampsWrapAt33Bits) {
    MpegTsMuxer muxer;
    std::vector<std::uint8_t> out;
    const std::uint64_t pts = kTsTimestampMask + 1 + 100;
    ASSERT_TRUE(muxer.write_video(test::idr_annexb(1), pts, true, out));
    const auto video = pes_of(read(out), kTsVideoPid);
    ASSERT_EQ(video.size(), 1U);
    EXPECT_EQ(video[0].pts, 100U);
    // PCR は PTS より前（0 をまたいで戻る）。
    EXPECT_EQ(video[0].pcr, (100 + kTsTimestampMask + 1 - kTsPcrLead) & kTsTimestampMask);
}

}  // namespace
}  // namespace vocroz::video::wire
