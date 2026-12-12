// SPDX-License-Identifier: AGPL-3.0-only
//
// IsolatedPluginProcessor（pa-engine 側）の検証。ホストの側は同じプロセスの IsolatedBlockServer を
// テストが呼んで進めるので、間に合う、間に合わない、を実時間に依らず決定的に再現できる。

#include "vocroz/plugin_host/isolated_plugin_processor.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/audio_core/midi_message.h"
#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/isolated_block_server.h"

#include "fakes/fake_block_signal.h"
#include "fakes/fake_plugin_processor.h"
#include "fakes/fake_shared_block_memory.h"

namespace vocroz::plugin_host {
namespace {

using audio_core::FakePluginProcessor;
using audio_core::MidiEvent;
using audio_core::PluginBusLayout;
using audio_core::PluginProcessContext;
using audio_core::PluginProcessStatus;

MidiEvent note_on(std::uint8_t note, std::uint32_t offset) {
    const std::array<std::uint8_t, 3> bytes = {0x90, note, 100};
    return audio_core::make_midi_event(bytes, offset);
}

// pa-engine 側の処理と、同じメモリにつないだホスト側をまとめた試験台。
class IsolatedPair {
public:
    explicit IsolatedPair(PluginBusLayout layout = {}, std::size_t plugin_latency = 0,
                          float gain = 1.0F)
        : plugin_(layout, plugin_latency, gain) {
        auto memory =
            std::make_unique<FakeSharedBlockMemory>(IsolatedBlockChannel::required_bytes());
        auto channel = IsolatedBlockChannel::create(memory->bytes());
        EXPECT_TRUE(channel.has_value());
        server_.emplace(channel.value(), plugin_);
        auto signal = std::make_unique<FakeBlockSignal>();
        signal_ = signal.get();
        auto processor = IsolatedPluginProcessor::create(
            std::move(memory), std::move(signal),
            IsolatedPluginProcessor::Config{layout, plugin_latency});
        EXPECT_TRUE(processor.has_value());
        processor_ = processor.value();
    }

    IsolatedPluginProcessor& processor() {
        return *processor_;
    }
    IsolatedBlockServer& server() {
        return *server_;
    }
    FakePluginProcessor& plugin() {
        return plugin_;
    }
    FakeBlockSignal& signal() {
        return *signal_;
    }

    // 1 ブロックを処理する。serve が true なら、依頼の後でホストが処理する（間に合う）。
    PluginProcessStatus run(std::span<float> left, std::span<float> right, bool serve,
                            std::span<const MidiEvent> midi = {}) {
        std::array<float*, 2> channels = {left.data(), right.data()};
        PluginProcessContext context;
        context.channels = channels;
        context.frames = left.size();
        context.midi = midi;
        const PluginProcessStatus status = processor_->process(context);
        if (serve) {
            (void)server_->serve_pending();
        }
        return status;
    }

private:
    FakePluginProcessor plugin_;
    std::optional<IsolatedBlockServer> server_;
    FakeBlockSignal* signal_ = nullptr;
    std::shared_ptr<IsolatedPluginProcessor> processor_;
};

// 1 から始まる連番の入力を、指定したブロックの長さで流し、出力を連ねて返す。
// serve_at(i) が false のブロックでは、ホストが間に合わなかったことにする。
template <typename ServeAt>
std::vector<float> stream(IsolatedPair& pair, const std::vector<std::size_t>& block_sizes,
                          ServeAt serve_at, std::vector<PluginProcessStatus>* statuses = nullptr) {
    std::vector<float> output;
    float next = 1.0F;
    for (std::size_t i = 0; i < block_sizes.size(); ++i) {
        std::vector<float> left(block_sizes[i]);
        std::vector<float> right(block_sizes[i]);
        for (std::size_t s = 0; s < left.size(); ++s) {
            left[s] = next;
            right[s] = -next;
            next += 1.0F;
        }
        const PluginProcessStatus status = pair.run(left, right, serve_at(i));
        if (statuses != nullptr) {
            statuses->push_back(status);
        }
        for (std::size_t s = 0; s < left.size(); ++s) {
            EXPECT_EQ(right[s], -left[s]);
        }
        output.insert(output.end(), left.begin(), left.end());
    }
    return output;
}

TEST(IsolatedPluginProcessorTest, ReportsPluginLatencyPlusOneBlock) {
    IsolatedPair pair(PluginBusLayout{2, 2}, 300);
    EXPECT_EQ(pair.processor().latency_samples(), 300 + kIsolationDelaySamples);
    EXPECT_EQ(pair.processor().latency_samples(), 300 + audio_core::kBlockSize);
    EXPECT_EQ(pair.processor().layout().input_channels, 2U);
    EXPECT_EQ(pair.processor().layout().output_channels, 2U);
}

TEST(IsolatedPluginProcessorTest, DelaysOutputByExactlyOneBlockEvenWithVariableBlockSizes) {
    IsolatedPair pair;
    const std::vector<std::size_t> sizes = {128, 64, 100, 128, 7, 128, 128, 33, 128, 128};
    const std::vector<float> output = stream(pair, sizes, [](std::size_t) { return true; });
    for (std::size_t t = 0; t < output.size(); ++t) {
        const float expected =
            t < kIsolationDelaySamples ? 0.0F : static_cast<float>(t - kIsolationDelaySamples + 1);
        ASSERT_EQ(output[t], expected) << "t=" << t;
    }
    EXPECT_EQ(pair.processor().late_blocks(), 0U);
    EXPECT_EQ(pair.signal().notified(), sizes.size());
}

TEST(IsolatedPluginProcessorTest, AddsTheReportedLatencyOfThePluginOnTopOfTheBlock) {
    IsolatedPair pair(PluginBusLayout{2, 2}, 50);
    const std::vector<std::size_t> sizes(8, 128);
    const std::vector<float> output = stream(pair, sizes, [](std::size_t) { return true; });
    const std::size_t total = pair.processor().latency_samples();
    for (std::size_t t = 0; t < output.size(); ++t) {
        const float expected = t < total ? 0.0F : static_cast<float>(t - total + 1);
        ASSERT_EQ(output[t], expected) << "t=" << t;
    }
}

TEST(IsolatedPluginProcessorTest, SilencesLateBlockAndResumesWithTheSameDelay) {
    IsolatedPair pair;
    const std::vector<std::size_t> sizes(12, 128);
    std::vector<PluginProcessStatus> statuses;
    // 5 番目のブロックの依頼を、ホストが次のブロックまでに処理しない。
    const std::vector<float> output =
        stream(pair, sizes, [](std::size_t i) { return i != 4; }, &statuses);
    for (const PluginProcessStatus status : statuses) {
        EXPECT_EQ(status, PluginProcessStatus::kOk);
    }
    EXPECT_EQ(pair.processor().late_blocks(), 1U);
    const auto block = [&](std::size_t i) { return std::span(output).subspan(i * 128, 128); };
    // 間に合わなかったブロック（5 番目の依頼を待っていた 6 番目）と、結果を捨てて遅れを
    // 作り直すブロック（7 番目）は無音になる。
    for (const float sample : block(5)) {
        EXPECT_EQ(sample, 0.0F);
    }
    for (const float sample : block(6)) {
        EXPECT_EQ(sample, 0.0F);
    }
    // 8 番目からは、また 1 ブロック遅れで入力が出る。
    for (std::size_t t = 7 * 128; t < output.size(); ++t) {
        ASSERT_EQ(output[t], static_cast<float>(t - kIsolationDelaySamples + 1)) << "t=" << t;
    }
    EXPECT_FALSE(pair.processor().fault() != IsolationFault::kNone);
}

TEST(IsolatedPluginProcessorTest, FailsWhenHostStaysLateForTheConsecutiveLimit) {
    IsolatedPair pair;
    std::vector<float> left(128, 1.0F);
    std::vector<float> right(128, 1.0F);
    ASSERT_EQ(pair.run(left, right, false), PluginProcessStatus::kOk);
    for (std::size_t i = 1; i < kIsolatedMaxConsecutiveLateBlocks; ++i) {
        ASSERT_EQ(pair.run(left, right, false), PluginProcessStatus::kOk) << i;
        EXPECT_EQ(left[0], 0.0F);
    }
    EXPECT_EQ(pair.processor().fault(), IsolationFault::kNone);
    EXPECT_EQ(pair.run(left, right, false), PluginProcessStatus::kNotResponding);
    EXPECT_EQ(pair.processor().fault(), IsolationFault::kDeadlineMissed);
    // 失敗の後は、ホストが戻っても失敗を返し続ける（読み込み直すまで戻さない）。
    (void)pair.server().serve_pending();
    EXPECT_EQ(pair.run(left, right, true), PluginProcessStatus::kNotResponding);
}

TEST(IsolatedPluginProcessorTest, FailsWhenHostIsLateTooOftenEvenIfNeverConsecutively) {
    IsolatedPair pair;
    const std::vector<std::size_t> sizes(3000, 128);
    std::vector<PluginProcessStatus> statuses;
    // 3 ブロックに 1 回間に合わない（約 33 %）。半分近くが無音の音を出し続けない。
    (void)stream(pair, sizes, [](std::size_t i) { return i % 3 != 0; }, &statuses);
    EXPECT_EQ(statuses.back(), PluginProcessStatus::kNotResponding);
    EXPECT_EQ(pair.processor().fault(), IsolationFault::kDeadlineMissed);
}

TEST(IsolatedPluginProcessorTest, ToleratesOccasionalLateBlocks) {
    IsolatedPair pair;
    const std::vector<std::size_t> sizes(2000, 128);
    std::vector<PluginProcessStatus> statuses;
    // 20 ブロック（約 53 ms）に 1 回間に合わない程度なら、失敗にしない。
    (void)stream(pair, sizes, [](std::size_t i) { return i % 20 != 0; }, &statuses);
    EXPECT_EQ(statuses.back(), PluginProcessStatus::kOk);
    EXPECT_EQ(pair.processor().fault(), IsolationFault::kNone);
    EXPECT_EQ(pair.processor().late_blocks(), 100U);
}

TEST(IsolatedPluginProcessorTest, FailsImmediatelyWhenHostIsLost) {
    IsolatedPair pair;
    std::vector<float> left(128, 1.0F);
    std::vector<float> right(128, 1.0F);
    ASSERT_EQ(pair.run(left, right, true), PluginProcessStatus::kOk);
    pair.processor().mark_host_lost();
    EXPECT_EQ(pair.run(left, right, true), PluginProcessStatus::kHostLost);
    EXPECT_EQ(pair.processor().fault(), IsolationFault::kHostLost);
}

TEST(IsolatedPluginProcessorTest, FailsWhenPluginFailsInsideHost) {
    IsolatedPair pair;
    pair.plugin().fail_after(2);
    std::vector<float> left(128, 1.0F);
    std::vector<float> right(128, 1.0F);
    std::vector<PluginProcessStatus> statuses;
    for (int i = 0; i < 5; ++i) {
        statuses.push_back(pair.run(left, right, true));
    }
    // 3 回目の依頼の失敗は、4 回目の処理の始めに分かる。
    EXPECT_EQ(statuses[2], PluginProcessStatus::kOk);
    EXPECT_EQ(statuses[3], PluginProcessStatus::kFailed);
    EXPECT_EQ(statuses[4], PluginProcessStatus::kFailed);
    EXPECT_EQ(pair.processor().fault(), IsolationFault::kPluginFailed);
}

TEST(IsolatedPluginProcessorTest, PassesMidiWithOffsetsToHost) {
    IsolatedPair pair(PluginBusLayout{0, 2});
    std::vector<float> left(128);
    std::vector<float> right(128);
    const std::vector<MidiEvent> midi = {note_on(60, 3), audio_core::make_note_off(0, 60, 90)};
    ASSERT_EQ(pair.run(left, right, true, midi), PluginProcessStatus::kOk);
    const auto& received = pair.plugin().received_midi();
    ASSERT_EQ(received.size(), 2U);
    EXPECT_EQ(received[0].event.sample_offset, 3U);
    EXPECT_EQ(received[0].event.data[1], 60);
    EXPECT_TRUE(audio_core::is_note_off(received[1].event));
    EXPECT_EQ(received[1].event.sample_offset, 90U);
}

TEST(IsolatedPluginProcessorTest, CarriesMidiOfLateBlockToTheNextRequest) {
    IsolatedPair pair(PluginBusLayout{0, 2});
    std::vector<float> left(128);
    std::vector<float> right(128);
    const std::vector<MidiEvent> on = {note_on(60, 10)};
    const std::vector<MidiEvent> off = {audio_core::make_note_off(0, 60, 50)};
    ASSERT_EQ(pair.run(left, right, false, on), PluginProcessStatus::kOk);
    // ホストが間に合わないブロックの Note Off は、捨てずに次の依頼の先頭で渡す。
    ASSERT_EQ(pair.run(left, right, false, off), PluginProcessStatus::kOk);
    (void)pair.server().serve_pending();
    ASSERT_EQ(pair.run(left, right, true), PluginProcessStatus::kOk);
    const auto& received = pair.plugin().received_midi();
    ASSERT_EQ(received.size(), 2U);
    EXPECT_EQ(received[0].call, 0U);
    EXPECT_EQ(received[1].call, 1U);
    EXPECT_TRUE(audio_core::is_note_off(received[1].event));
    EXPECT_EQ(received[1].event.sample_offset, 0U);
}

TEST(IsolatedPluginProcessorTest, FeedsMonoInputAndReadsStereoOutput) {
    IsolatedPair pair(PluginBusLayout{1, 2});
    std::vector<float> left(128, 0.5F);
    std::vector<float> right(128, 0.0F);
    ASSERT_EQ(pair.run(left, right, true), PluginProcessStatus::kOk);
    std::fill(left.begin(), left.end(), 0.25F);
    std::fill(right.begin(), right.end(), 0.0F);
    ASSERT_EQ(pair.run(left, right, true), PluginProcessStatus::kOk);
    // 1 ブロック前のモノラル入力が、両チャンネルに出る。
    EXPECT_EQ(left[0], 0.5F);
    EXPECT_EQ(right[0], 0.5F);
    EXPECT_EQ(pair.plugin().last_channel_count(), 2U);
}

}  // namespace
}  // namespace vocroz::plugin_host
