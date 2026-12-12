// SPDX-License-Identifier: AGPL-3.0-only
//
// ClientMidiSender の単体テスト。送信ミュート中は送らないこと、起こしてすぐ送ること、子機の時刻を
// 載せること、ミュートとデバイスを閉じたときの Panic、送れなかったときの Panic の送り直し、
// キューのあふれの扱いを検証する。

#include "vocroz/session/client_midi_sender.h"

#include <chrono>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/transport/control_lane.h"

#include "fakes/fake_host_link.h"
#include "wire/midi_message_codec.h"

namespace vocroz::session {
namespace {

audio_core::TimestampedMidiMessage message(
    std::uint8_t status, std::uint8_t data1, std::uint8_t data2,
    std::chrono::microseconds at = std::chrono::microseconds(1000)) {
    audio_core::TimestampedMidiMessage m;
    m.timestamp = common::Clock::TimePoint(at);
    m.data = {status, data1, data2};
    m.size = 3;
    return m;
}

wire::PeerMidiMessage decode(const std::vector<std::uint8_t>& bytes) {
    auto decoded = wire::decode_midi(bytes);
    EXPECT_TRUE(decoded.has_value());
    return decoded ? decoded.value() : wire::PeerMidiMessage{};
}

struct Rig {
    FakeHostLink link;
    int wakeups = 0;
    ClientMidiSender sender{link, [this] { ++wakeups; }};
};

TEST(ClientMidiSenderTest, StartsMutedAndSendsNothing) {
    Rig rig;
    rig.sender.on_midi_message(message(0x90, 60, 100));
    rig.sender.flush();
    EXPECT_EQ(rig.wakeups, 0);
    EXPECT_TRUE(rig.link.sent_midi().empty());
}

TEST(ClientMidiSenderTest, WakesControlThreadAndSendsWithSenderTime) {
    Rig rig;
    rig.sender.set_muted(false);
    rig.sender.on_midi_message(message(0x90, 60, 100, std::chrono::microseconds(5'000'000'123)));
    EXPECT_EQ(rig.wakeups, 1);
    rig.sender.flush();
    ASSERT_EQ(rig.link.sent_midi().size(), 1U);
    const auto sent = decode(rig.link.sent_midi()[0]);
    EXPECT_FALSE(sent.panic);
    ASSERT_EQ(sent.events.size(), 1U);
    // マイクロ秒の下位 32 ビット（桁あふれで一周する）。
    EXPECT_EQ(sent.events[0].sender_time_us, static_cast<std::uint32_t>(5'000'000'123ULL));
    EXPECT_EQ(sent.events[0].data[1], 60);
    EXPECT_EQ(sent.events[0].size, 3);
}

TEST(ClientMidiSenderTest, SendsQueuedEventsTogetherInOrder) {
    Rig rig;
    rig.sender.set_muted(false);
    rig.sender.on_midi_message(message(0x90, 60, 100));
    rig.sender.on_midi_message(message(0x80, 60, 0));
    rig.sender.on_midi_message(message(0xB0, 64, 127));
    rig.sender.flush();
    ASSERT_EQ(rig.link.sent_midi().size(), 1U);
    const auto sent = decode(rig.link.sent_midi()[0]);
    ASSERT_EQ(sent.events.size(), 3U);
    EXPECT_EQ(sent.events[0].data[0], 0x90);
    EXPECT_EQ(sent.events[1].data[0], 0x80);
    EXPECT_EQ(sent.events[2].data[0], 0xB0);
}

TEST(ClientMidiSenderTest, SplitsLongBurstsIntoMessagesThatFitTheLane) {
    Rig rig;
    rig.sender.set_muted(false);
    for (int i = 0; i < 600; ++i) {
        rig.sender.on_midi_message(message(0xB0, 1, static_cast<std::uint8_t>(i % 128)));
    }
    rig.sender.flush();
    ASSERT_GE(rig.link.sent_midi().size(), 2U);
    std::size_t total = 0;
    for (const auto& bytes : rig.link.sent_midi()) {
        EXPECT_LE(bytes.size(), transport::kMaxControlMessageBytes);
        total += decode(bytes).events.size();
    }
    EXPECT_EQ(total, 600U);
}

TEST(ClientMidiSenderTest, IgnoresMessagesThatAreNotChannelMessages) {
    Rig rig;
    rig.sender.set_muted(false);
    audio_core::TimestampedMidiMessage sysex = message(0xF0, 1, 2);
    rig.sender.on_midi_message(sysex);
    rig.sender.flush();
    EXPECT_TRUE(rig.link.sent_midi().empty());
}

TEST(ClientMidiSenderTest, MutingAfterPlayingSendsPanicAndDropsQueued) {
    Rig rig;
    rig.sender.set_muted(false);
    rig.sender.on_midi_message(message(0x90, 60, 100));
    rig.sender.flush();
    // ミュートの直前に弾いて、まだ送っていない音は送らない。
    rig.sender.on_midi_message(message(0x90, 62, 100));
    rig.sender.set_muted(true);
    ASSERT_EQ(rig.link.sent_midi().size(), 2U);
    EXPECT_TRUE(decode(rig.link.sent_midi()[1]).panic);
    rig.sender.flush();
    EXPECT_EQ(rig.link.sent_midi().size(), 2U);
    // ミュート中に弾いても送らない。
    rig.sender.on_midi_message(message(0x90, 64, 100));
    rig.sender.flush();
    EXPECT_EQ(rig.link.sent_midi().size(), 2U);
}

TEST(ClientMidiSenderTest, MutingWithoutPlayingSendsNoPanic) {
    Rig rig;
    rig.sender.set_muted(false);
    rig.sender.set_muted(true);
    EXPECT_TRUE(rig.link.sent_midi().empty());
}

TEST(ClientMidiSenderTest, ReleaseAfterPlayingSendsPanicOnce) {
    Rig rig;
    rig.sender.set_muted(false);
    rig.sender.on_midi_message(message(0x90, 60, 100));
    rig.sender.flush();
    rig.sender.release();
    rig.sender.release();
    ASSERT_EQ(rig.link.sent_midi().size(), 2U);
    EXPECT_TRUE(decode(rig.link.sent_midi()[1]).panic);
}

TEST(ClientMidiSenderTest, RetriesPanicThatCouldNotBeSentBeforeNewEvents) {
    Rig rig;
    rig.sender.set_muted(false);
    rig.sender.on_midi_message(message(0x90, 60, 100));
    rig.sender.flush();
    rig.link.fail_midi(true);
    rig.sender.release();
    // 接続がない間に弾いた音は送らない（Panic より先に新しい音を送らない）。
    rig.sender.on_midi_message(message(0x90, 62, 100));
    rig.sender.flush();
    rig.link.fail_midi(false);
    rig.sender.flush();
    ASSERT_EQ(rig.link.sent_midi().size(), 2U);
    EXPECT_TRUE(decode(rig.link.sent_midi()[1]).panic);
    rig.sender.on_midi_message(message(0x90, 64, 100));
    rig.sender.flush();
    ASSERT_EQ(rig.link.sent_midi().size(), 3U);
    EXPECT_EQ(decode(rig.link.sent_midi()[2]).events[0].data[1], 64);
}

TEST(ClientMidiSenderTest, FailedSendAfterPlayingLeadsToPanic) {
    Rig rig;
    rig.sender.set_muted(false);
    rig.sender.on_midi_message(message(0x90, 60, 100));
    rig.sender.flush();
    rig.link.fail_midi(true);
    // この Note Off が届かないと音が残るので、送れるようになったら Panic を送る。
    rig.sender.on_midi_message(message(0x80, 60, 0));
    rig.sender.flush();
    EXPECT_EQ(rig.sender.dropped_count(), 1U);
    rig.link.fail_midi(false);
    rig.sender.flush();
    ASSERT_EQ(rig.link.sent_midi().size(), 2U);
    EXPECT_TRUE(decode(rig.link.sent_midi()[1]).panic);
}

TEST(ClientMidiSenderTest, OverflowDroppingReleaseMessageLeadsToPanic) {
    Rig rig;
    rig.sender.set_muted(false);
    for (std::size_t i = 0; i < kClientMidiQueueCapacity; ++i) {
        rig.sender.on_midi_message(message(0x90, 60, 100));
    }
    rig.sender.on_midi_message(message(0x80, 60, 0));  // あふれて落ちる
    EXPECT_EQ(rig.sender.dropped_count(), 1U);
    rig.sender.flush();
    // 落としたより後のぶんだけを送ると音が残るので、溜まったぶんを捨てて Panic にする。
    ASSERT_EQ(rig.link.sent_midi().size(), 1U);
    EXPECT_TRUE(decode(rig.link.sent_midi()[0]).panic);
}

TEST(ClientMidiSenderTest, OverflowDroppingNoteOnOnlyKeepsSending) {
    Rig rig;
    rig.sender.set_muted(false);
    for (std::size_t i = 0; i <= kClientMidiQueueCapacity; ++i) {
        rig.sender.on_midi_message(message(0x90, 60, 100));
    }
    rig.sender.flush();
    std::size_t total = 0;
    for (const auto& bytes : rig.link.sent_midi()) {
        const auto sent = decode(bytes);
        EXPECT_FALSE(sent.panic);
        total += sent.events.size();
    }
    EXPECT_EQ(total, kClientMidiQueueCapacity);
}

}  // namespace
}  // namespace vocroz::session
