// SPDX-License-Identifier: AGPL-3.0-only
//
// 既存のインスタンスへの引数の受け渡し（instance_forwarding）のテスト。
// 要求の往復、不正な要求の拒否、送る側と受け取る側の応答の手順を確かめる。

#include "instance_forwarding.h"

#include <chrono>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/control_protocol/constants.h"

#include "fakes/fake_logger.h"
#include "fakes/fake_message_channel.h"

namespace vocroz::pa_desktop {
namespace {

using control_protocol::FakeMessageChannel;
using std::chrono::milliseconds;

TEST(InstanceForwardingTest, RoundTripsInvite) {
    const ForwardRequest request{.join = "vocroz://join?code=7KQ2-M9XD"};
    EXPECT_EQ(decode_forward_request(encode_forward_request(request)).value(), request);
}

TEST(InstanceForwardingTest, RoundTripsActivationOnly) {
    const ForwardRequest request{};
    EXPECT_EQ(decode_forward_request(encode_forward_request(request)).value(), request);
}

TEST(InstanceForwardingTest, TakesOnlyTheInviteFromLaunchOptions) {
    LaunchOptions options;
    options.mode = Mode::kClient;
    options.join = "ABCDE-12345";
    options.lang = "en";
    EXPECT_EQ(forward_request_from(options), (ForwardRequest{.join = "ABCDE-12345"}));
    EXPECT_EQ(forward_request_from(LaunchOptions{}), ForwardRequest{});
}

TEST(InstanceForwardingTest, KeepsNonAsciiInvite) {
    const ForwardRequest request{.join = "https://vocroz.example/join#招待"};
    EXPECT_EQ(decode_forward_request(encode_forward_request(request)).value(), request);
}

TEST(InstanceForwardingTest, RejectsMalformedMessages) {
    for (const std::string_view message :
         {"", "hello", "vocroz-forward/2", "vocroz-forward/1\nlang=en",
          "vocroz-forward/1\njoin=A\njoin=B", "vocroz-forward/1 ok"}) {
        const auto parsed = decode_forward_request(message);
        ASSERT_FALSE(parsed) << message;
        EXPECT_EQ(parsed.error(), ForwardParseError::kMalformed) << message;
    }
}

TEST(InstanceForwardingTest, RejectsBadInvites) {
    const std::string too_long(control_protocol::kMaxInviteBytes + 1, 'a');
    for (const std::string& invite :
         {std::string{}, too_long, std::string{"AB\tCD"}, std::string{"AB\rCD"},
          std::string{"AB\x7f"}, std::string{"\xff\xfe"}, std::string{"\xc0\xaf"},
          std::string{"\xed\xa0\x80"}, std::string{"\xe3\x81"}}) {
        const auto parsed = decode_forward_request("vocroz-forward/1\njoin=" + invite);
        ASSERT_FALSE(parsed);
        EXPECT_EQ(parsed.error(), ForwardParseError::kBadInvite);
    }
    // 上限ちょうどは受け付ける。
    const std::string longest(control_protocol::kMaxInviteBytes, 'a');
    EXPECT_TRUE(decode_forward_request("vocroz-forward/1\njoin=" + longest));
}

TEST(ForwardSenderTest, AcceptedWhenAckArrives) {
    FakeMessageChannel channel;
    ForwardSender sender{channel};
    ASSERT_TRUE(sender.send(ForwardRequest{.join = "ABCDE-12345"}));
    ASSERT_EQ(channel.sent().size(), 1U);
    EXPECT_EQ(decode_forward_request(channel.sent()[0]).value().join, "ABCDE-12345");
    channel.deliver(forward_ack_message());
    EXPECT_EQ(sender.wait(milliseconds{0}), ForwardOutcome::kAccepted);
}

TEST(ForwardSenderTest, NoReplyWhenNothingArrives) {
    FakeMessageChannel channel;
    ForwardSender sender{channel};
    ASSERT_TRUE(sender.send(ForwardRequest{}));
    channel.deliver("something else");
    EXPECT_EQ(sender.wait(milliseconds{1}), ForwardOutcome::kNoReply);
}

TEST(ForwardSenderTest, ClosedWhenChannelCloses) {
    FakeMessageChannel channel;
    ForwardSender sender{channel};
    ASSERT_TRUE(sender.send(ForwardRequest{}));
    channel.close();
    EXPECT_EQ(sender.wait(milliseconds{1000}), ForwardOutcome::kClosed);
}

TEST(ForwardSenderTest, ClosedWhenSendFails) {
    FakeMessageChannel channel;
    channel.close();
    ForwardSender sender{channel};
    EXPECT_FALSE(sender.send(ForwardRequest{}));
    EXPECT_EQ(sender.wait(milliseconds{1000}), ForwardOutcome::kClosed);
}

TEST(ForwardSenderTest, DetachesListenerOnDestruction) {
    FakeMessageChannel channel;
    { ForwardSender sender{channel}; }
    EXPECT_EQ(channel.current_listener(), nullptr);
}

TEST(ForwardReceiverTest, AcksAndHandsOverValidRequest) {
    FakeMessageChannel channel;
    common::FakeLogger logger;
    std::vector<ForwardRequest> received;
    ForwardReceiver receiver{channel, logger,
                             [&](ForwardRequest request) { received.push_back(request); }};
    channel.deliver(encode_forward_request(ForwardRequest{.join = "ABCDE-12345"}));
    ASSERT_EQ(received.size(), 1U);
    EXPECT_EQ(received[0].join, "ABCDE-12345");
    ASSERT_EQ(channel.sent().size(), 1U);
    EXPECT_EQ(channel.sent()[0], forward_ack_message());
}

TEST(ForwardReceiverTest, IgnoresInvalidRequestWithoutAck) {
    FakeMessageChannel channel;
    common::FakeLogger logger;
    int calls = 0;
    ForwardReceiver receiver{channel, logger, [&](ForwardRequest) { ++calls; }};
    channel.deliver("vocroz-forward/1\njoin=\x01");
    EXPECT_EQ(calls, 0);
    EXPECT_TRUE(channel.sent().empty());
}

TEST(ForwardReceiverTest, SenderAndReceiverAgree) {
    // 送る側の文字列を受け取る側がそのまま受け付け、受け取る側の応答を送る側が受理する。
    FakeMessageChannel to_existing;
    FakeMessageChannel to_second;
    common::FakeLogger logger;
    std::vector<ForwardRequest> received;
    ForwardReceiver receiver{to_existing, logger,
                             [&](ForwardRequest request) { received.push_back(request); }};
    ForwardSender sender{to_second};
    ASSERT_TRUE(sender.send(ForwardRequest{.join = "vocroz://join?code=7KQ2-M9XD"}));
    to_existing.deliver(to_second.sent().at(0));
    to_second.deliver(to_existing.sent().at(0));
    EXPECT_EQ(sender.wait(milliseconds{0}), ForwardOutcome::kAccepted);
    ASSERT_EQ(received.size(), 1U);
    EXPECT_EQ(received[0].join, "vocroz://join?code=7KQ2-M9XD");
}

}  // namespace
}  // namespace vocroz::pa_desktop
