// SPDX-License-Identifier: AGPL-3.0-only
//
// IsolatedBlockServer（ホスト側）の検証。依頼の中身は別のプロセスが書くので、範囲の外の値を
// 確かめてからプラグインを呼ぶこと。

#include "vocroz/plugin_host/isolated_block_server.h"

#include <atomic>
#include <cstdint>

#include <gtest/gtest.h>

#include "vocroz/audio_core/midi_message.h"

#include "fakes/fake_block_signal.h"
#include "fakes/fake_plugin_processor.h"
#include "fakes/fake_shared_block_memory.h"
#include "wire/isolated_block_layout.h"

namespace vocroz::plugin_host {
namespace {

using audio_core::FakePluginProcessor;

class IsolatedBlockServerTest : public ::testing::Test {
protected:
    IsolatedBlockServerTest()
        : memory_(IsolatedBlockChannel::required_bytes()),
          channel_(IsolatedBlockChannel::create(memory_.bytes()).value()),
          header_(*reinterpret_cast<wire::IsolatedBlockHeader*>(memory_.bytes().data())),
          slot_(*reinterpret_cast<wire::IsolatedBlockSlot*>(memory_.bytes().data() +
                                                            wire::kSlotOffset)) {}

    void request(std::uint32_t frames, std::uint32_t midi_count = 0) {
        slot_.frames = frames;
        slot_.midi_count = midi_count;
        header_.request_seq.store(header_.request_seq.load() + 1);
    }

    FakeSharedBlockMemory memory_;
    IsolatedBlockChannel channel_;
    wire::IsolatedBlockHeader& header_;
    wire::IsolatedBlockSlot& slot_;
    FakePluginProcessor plugin_{{2, 2}, 0, 0.5F};
};

TEST_F(IsolatedBlockServerTest, ProcessesRequestInPlaceAndAnswersWithSameNumber) {
    IsolatedBlockServer server(channel_, plugin_);
    EXPECT_FALSE(server.serve_pending());
    slot_.audio[0][0] = 1.0F;
    slot_.audio[1][0] = -1.0F;
    request(128);
    EXPECT_TRUE(server.serve_pending());
    EXPECT_EQ(header_.response_seq.load(), header_.request_seq.load());
    EXPECT_EQ(header_.response_status.load(), wire::kResponseOk);
    EXPECT_EQ(slot_.audio[0][0], 0.5F);
    EXPECT_EQ(slot_.audio[1][0], -0.5F);
    EXPECT_FALSE(server.serve_pending());
}

TEST_F(IsolatedBlockServerTest, IgnoresRequestsLeftBeforeItAttached) {
    request(128);
    IsolatedBlockServer server(channel_, plugin_);
    EXPECT_FALSE(server.serve_pending());
    EXPECT_EQ(plugin_.process_count(), 0U);
}

TEST_F(IsolatedBlockServerTest, RejectsOutOfRangeFramesWithoutCallingPlugin) {
    IsolatedBlockServer server(channel_, plugin_);
    request(static_cast<std::uint32_t>(kIsolatedMaxFrames + 1));
    EXPECT_TRUE(server.serve_pending());
    EXPECT_EQ(header_.response_status.load(), wire::kResponseFailed);
    EXPECT_EQ(plugin_.process_count(), 0U);
}

TEST_F(IsolatedBlockServerTest, RejectsTooManyMidiEventsWithoutCallingPlugin) {
    IsolatedBlockServer server(channel_, plugin_);
    request(128, static_cast<std::uint32_t>(kIsolatedMaxMidiEvents + 1));
    EXPECT_TRUE(server.serve_pending());
    EXPECT_EQ(header_.response_status.load(), wire::kResponseFailed);
    EXPECT_EQ(plugin_.process_count(), 0U);
}

TEST_F(IsolatedBlockServerTest, ClampsMidiOffsetsInsideTheBlock) {
    FakePluginProcessor instrument({0, 2});
    IsolatedBlockServer server(channel_, instrument);
    slot_.midi[0] = audio_core::make_note_off(0, 60, 1000);
    request(64, 1);
    EXPECT_TRUE(server.serve_pending());
    ASSERT_EQ(instrument.received_midi().size(), 1U);
    EXPECT_EQ(instrument.received_midi()[0].event.sample_offset, 63U);
}

TEST_F(IsolatedBlockServerTest, KeepsAnsweringFailureAfterPluginFails) {
    plugin_.fail_after(0);
    IsolatedBlockServer server(channel_, plugin_);
    request(128);
    EXPECT_TRUE(server.serve_pending());
    EXPECT_EQ(header_.response_status.load(), wire::kResponseFailed);
    request(128);
    EXPECT_TRUE(server.serve_pending());
    EXPECT_EQ(header_.response_status.load(), wire::kResponseFailed);
    EXPECT_EQ(plugin_.process_count(), 1U);
}

TEST_F(IsolatedBlockServerTest, RunServesUntilStopped) {
    IsolatedBlockServer server(channel_, plugin_);
    FakeBlockSignal signal;
    std::atomic<bool> stop{true};
    request(128);
    server.run(signal, stop, std::chrono::milliseconds(1));
    // 止める指示が先に出ていれば、何も処理しない。
    EXPECT_EQ(plugin_.process_count(), 0U);
}

}  // namespace
}  // namespace vocroz::plugin_host
