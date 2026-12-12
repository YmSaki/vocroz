// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video のコントロールスレッドの仕事（VideoProcessRuntime）の単体テスト。hello と heartbeat の
// 送り方、shutdown とパイプの切断で止まること、録画と外部出力の音声のリングを読んで空け、
// pa-engine が捨てた区間を数えることを確かめる（docs/adr/0046-video-architecture.md）。

#include "video_process_runtime.h"

#include <array>
#include <memory>
#include <new>
#include <span>

#include <gtest/gtest.h>

#include "vocroz/video/audio_feed_ring.h"
#include "vocroz/video/audio_feed_writer.h"
#include "vocroz/video/link_codec.h"

#include "fakes/fake_clock.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_message_channel.h"

namespace vocroz::pa_video {
namespace {

using namespace std::chrono_literals;

// 共有メモリの代わりの、キャッシュラインの境界から始まるメモリ。
class FeedMemory {
public:
    FeedMemory()
        : data_(static_cast<std::byte*>(::operator new[](video::AudioFeedRing::required_bytes(),
                                                         std::align_val_t{kAlignment}))) {}
    std::span<std::byte> span() {
        return {data_.get(), video::AudioFeedRing::required_bytes()};
    }

private:
    static constexpr std::size_t kAlignment = 64;
    struct Deleter {
        void operator()(std::byte* p) const noexcept {
            ::operator delete[](p, std::align_val_t{kAlignment});
        }
    };
    std::unique_ptr<std::byte[], Deleter> data_;
};

class VideoProcessRuntimeTest : public ::testing::Test {
protected:
    void push_block(std::uint64_t first_sample) {
        std::array<float, video::kAudioFeedFramesPerSlot> samples{};
        writer_.push_stereo(audio_core::StreamBlockTiming{first_sample, std::nullopt}, samples,
                            samples);
    }

    std::size_t heartbeats_sent() const {
        std::size_t count = 0;
        for (const auto& message : link_.sent()) {
            const auto decoded = video::decode_video_to_engine(message);
            if (decoded && std::holds_alternative<video::VideoHeartbeat>(decoded.value())) {
                ++count;
            }
        }
        return count;
    }

    FeedMemory memory_;
    video::AudioFeedRing ring_ = video::AudioFeedRing::create(memory_.span()).value();
    video::AudioFeedWriter writer_{ring_, nullptr};
    video::AudioFeedReader reader_{video::AudioFeedRing::attach(memory_.span()).value()};
    common::FakeClock clock_;
    common::FakeLogger logger_;
    control_protocol::FakeMessageChannel link_;
    VideoProcessRuntime runtime_{VideoProcessRuntime::Ports{link_, reader_, clock_, logger_}};
};

TEST_F(VideoProcessRuntimeTest, SaysHelloFirstThenSendsHeartbeatsEveryInterval) {
    runtime_.start();
    ASSERT_EQ(link_.sent().size(), 1U);
    const auto hello = video::decode_video_to_engine(link_.sent()[0]);
    ASSERT_TRUE(hello.has_value());
    EXPECT_EQ(std::get<video::VideoHello>(hello.value()).protocol_version,
              video::kLinkProtocolVersion);

    // 5 ms ごとの周期処理で、500 ms ごとに 1 回だけ送る。
    for (int i = 0; i < 400; ++i) {
        clock_.advance(5ms);
        runtime_.tick();
    }
    EXPECT_EQ(heartbeats_sent(), 4U);
    const auto last = video::decode_video_to_engine(link_.sent().back());
    EXPECT_EQ(std::get<video::VideoHeartbeat>(last.value()).sequence, 4U);
    EXPECT_FALSE(runtime_.stop_requested());
}

TEST_F(VideoProcessRuntimeTest, DoesNotBurstHeartbeatsAfterALongStall) {
    runtime_.start();
    clock_.advance(10s);
    runtime_.tick();
    runtime_.tick();
    EXPECT_EQ(heartbeats_sent(), 1U);
    clock_.advance(video::kHeartbeatInterval);
    runtime_.tick();
    EXPECT_EQ(heartbeats_sent(), 2U);
}

TEST_F(VideoProcessRuntimeTest, StopsOnShutdown) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoShutdown{}));
    EXPECT_TRUE(runtime_.stop_requested());
    EXPECT_TRUE(runtime_.shutdown_received());
}

TEST_F(VideoProcessRuntimeTest, StopsWhenPipeCloses) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.close();
    EXPECT_TRUE(runtime_.stop_requested());
    EXPECT_FALSE(runtime_.shutdown_received());
}

TEST_F(VideoProcessRuntimeTest, StopsWhenHelloOrHeartbeatCannotBeSent) {
    link_.close();
    runtime_.start();
    EXPECT_TRUE(runtime_.stop_requested());
}

TEST_F(VideoProcessRuntimeTest, IgnoresMalformedMessages) {
    runtime_.start();
    runtime_.on_message("{\"type\":\"shutdown\",\"x\":1}");
    runtime_.on_message("garbage");
    EXPECT_FALSE(runtime_.stop_requested());
}

TEST_F(VideoProcessRuntimeTest, DrainsTheFeedAndCountsGaps) {
    runtime_.start();
    push_block(0);
    push_block(video::kAudioFeedFramesPerSlot);
    // pa-engine が 1 ブロック捨てた区間。
    push_block(3 * video::kAudioFeedFramesPerSlot);
    runtime_.tick();
    EXPECT_EQ(runtime_.blocks_read(), 3U);
    EXPECT_EQ(runtime_.gaps(), 1U);

    // 読んで空けたので、リングの容量を超えて書いても捨てずに済む。
    for (std::size_t i = 4; i < 4 + video::kAudioFeedSlotCount; ++i) {
        push_block(i * video::kAudioFeedFramesPerSlot);
    }
    runtime_.tick();
    EXPECT_EQ(ring_.dropped_blocks(), 0U);
    EXPECT_EQ(runtime_.gaps(), 1U);
}

}  // namespace
}  // namespace vocroz::pa_video
