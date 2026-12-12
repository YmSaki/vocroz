// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-video の間のメッセージの JSON の単体テスト。形が両方のプロセスで同じに
// 読めることと、相手のプロセスからの不正な文字列を拒むことを確かめる。

#include <string>

#include <gtest/gtest.h>

#include "vocroz/video/link_codec.h"

namespace vocroz::video {
namespace {

TEST(LinkMessageCodecTest, EncodesVideoToEngineMessages) {
    EXPECT_EQ(encode_video_to_engine(VideoHello{1}), R"({"protocol_version":1,"type":"hello"})");
    EXPECT_EQ(encode_video_to_engine(VideoHeartbeat{12}), R"({"seq":12,"type":"heartbeat"})");
}

TEST(LinkMessageCodecTest, EncodesEngineToVideoMessages) {
    EXPECT_EQ(encode_engine_to_video(VideoShutdown{}), R"({"type":"shutdown"})");
}

TEST(LinkMessageCodecTest, RoundTripsAllMessages) {
    for (const VideoToEngineMessage& message :
         {VideoToEngineMessage{VideoHello{kLinkProtocolVersion}},
          VideoToEngineMessage{VideoHeartbeat{0}},
          VideoToEngineMessage{VideoHeartbeat{UINT64_MAX}}}) {
        const auto decoded = decode_video_to_engine(encode_video_to_engine(message));
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded.value(), message);
    }
    const auto shutdown = decode_engine_to_video(encode_engine_to_video(VideoShutdown{}));
    ASSERT_TRUE(shutdown.has_value());
    EXPECT_TRUE(std::holds_alternative<VideoShutdown>(shutdown.value()));
}

TEST(LinkMessageCodecTest, RejectsMalformedJson) {
    EXPECT_EQ(decode_video_to_engine("").error(), LinkDecodeError::kMalformed);
    EXPECT_EQ(decode_video_to_engine("{").error(), LinkDecodeError::kMalformed);
    EXPECT_EQ(decode_video_to_engine("[1]").error(), LinkDecodeError::kMalformed);
    EXPECT_EQ(decode_engine_to_video("\"shutdown\"").error(), LinkDecodeError::kMalformed);
}

TEST(LinkMessageCodecTest, RejectsTooLargeMessage) {
    const std::string large(kMaxLinkMessageBytes + 1, ' ');
    EXPECT_EQ(decode_video_to_engine(large).error(), LinkDecodeError::kTooLarge);
    EXPECT_EQ(decode_engine_to_video(large).error(), LinkDecodeError::kTooLarge);
}

TEST(LinkMessageCodecTest, RejectsUnknownOrMissingType) {
    EXPECT_EQ(decode_video_to_engine(R"({"seq":1})").error(), LinkDecodeError::kUnknownType);
    EXPECT_EQ(decode_video_to_engine(R"({"type":1})").error(), LinkDecodeError::kUnknownType);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"shutdown"})").error(),
              LinkDecodeError::kUnknownType);
    EXPECT_EQ(decode_engine_to_video(R"({"type":"heartbeat","seq":1})").error(),
              LinkDecodeError::kUnknownType);
}

TEST(LinkMessageCodecTest, RejectsInvalidFields) {
    // 負の数、小数、文字列、範囲外、フィールドの欠け、余計なフィールド。
    EXPECT_EQ(decode_video_to_engine(R"({"type":"heartbeat","seq":-1})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"heartbeat","seq":1.5})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"heartbeat","seq":"1"})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"hello","protocol_version":4294967296})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"hello"})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_video_to_engine(R"({"type":"heartbeat","seq":1,"extra":0})").error(),
              LinkDecodeError::kInvalidField);
    EXPECT_EQ(decode_engine_to_video(R"({"type":"shutdown","now":true})").error(),
              LinkDecodeError::kInvalidField);
}

}  // namespace
}  // namespace vocroz::video
