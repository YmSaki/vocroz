// SPDX-License-Identifier: AGPL-3.0-only
//
// アウトオブプロセスのプラグイン（docs/adr/0063-plugin-out-of-process.md）を、親機のミキサー
// （audio-core の Mixer）のグラフに挿した結合テスト。
// ホストの側は同じプロセスの IsolatedBlockServer をテストが進めるので、「ホストが 1 ブロックの
// 周期の中で処理を終える」「止まる」をオーディオの周期ごとに決定的に再現できる（実時間を待たない）。
//
// 確かめること:
// - 受け渡しで増える 1 ブロック（128 サンプル）がプラグインの遅延に足されて PDC に入り、
//   プラグインを通る経路と通らない経路が合流点でサンプル単位でそろう
// - ホストが止まったら、プラグインの経路だけが無音になり、失敗の印が立ち、ほかの経路は鳴り続ける

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/audio_core/constants.h"
#include "vocroz/audio_core/graph_description.h"
#include "vocroz/audio_core/latency_compensation.h"
#include "vocroz/audio_core/mixer.h"
#include "vocroz/audio_core/plugin_fault.h"
#include "vocroz/plugin_host/constants.h"
#include "vocroz/plugin_host/isolated_block_server.h"
#include "vocroz/plugin_host/isolated_plugin_processor.h"

#include "fakes/fake_block_signal.h"
#include "fakes/fake_plugin_processor.h"
#include "fakes/fake_shared_block_memory.h"

namespace vocroz {
namespace {

using audio_core::FaderId;
using audio_core::NodeId;
using audio_core::NodeSpec;

// プラグイン自身が報告する遅延。
constexpr std::size_t kPluginLatency = 32;
// 振幅。2 つの経路が重なっても安全リミッターにかからない大きさにする。
constexpr float kAmplitude = 0.25F;
// 最初のインパルスの位置（1 秒後）。フェーダーのランプが済んでから鳴らす。
constexpr std::uint64_t kFirstImpulse = audio_core::kSampleRate;

// 決まったサンプル位置でだけ kAmplitude を出すソース。2 つの経路に同じ時刻の音を流すため、
// 同じ位置の一覧を持つソースを 2 つ作る。
class ImpulseSource final : public audio_core::AudioSource {
public:
    explicit ImpulseSource(std::vector<std::uint64_t> positions)
        : positions_(std::move(positions)) {}

    [[nodiscard]] std::size_t channel_count() const noexcept override {
        return 1;
    }

    void pull(float* const* channels, std::size_t frames) noexcept VOCROZ_NONBLOCKING override {
        for (std::size_t i = 0; i < frames; ++i) {
            const std::uint64_t at = position_ + i;
            bool hit = false;
            for (const std::uint64_t p : positions_) {
                hit = hit || p == at;
            }
            channels[0][i] = hit ? kAmplitude : 0.0F;
        }
        position_ += frames;
    }

private:
    std::vector<std::uint64_t> positions_;
    std::uint64_t position_ = 0;
};

class PluginIsolationTest : public ::testing::Test {
protected:
    // ソース 1 → プラグイン 2 → ストリップ 3 ─┐
    // ソース 4 ──────────────→ ストリップ 5 ─┴→ バス 6 → 出力 7
    void build(std::shared_ptr<audio_core::PluginProcessor> plugin,
               const std::vector<std::uint64_t>& impulses) {
        fault_ = std::make_shared<audio_core::PluginFault>();
        graph_.nodes = {NodeSpec::make_source(NodeId{1}, std::make_shared<ImpulseSource>(impulses)),
                        NodeSpec::make_plugin(NodeId{2}, std::move(plugin), fault_),
                        NodeSpec::make_strip(NodeId{3}, FaderId{0}, std::nullopt),
                        NodeSpec::make_source(NodeId{4}, std::make_shared<ImpulseSource>(impulses)),
                        NodeSpec::make_strip(NodeId{5}, FaderId{1}, std::nullopt),
                        NodeSpec::make_bus(NodeId{6}, FaderId{2}, std::nullopt),
                        NodeSpec::make_output(NodeId{7}, std::nullopt)};
        graph_.connections = {{NodeId{1}, NodeId{2}}, {NodeId{2}, NodeId{3}},
                              {NodeId{3}, NodeId{6}}, {NodeId{4}, NodeId{5}},
                              {NodeId{5}, NodeId{6}}, {NodeId{6}, NodeId{7}}};
        ASSERT_TRUE(mixer_.apply_graph(graph_).has_value());
        for (const std::uint16_t fader : {std::uint16_t{0}, std::uint16_t{1}, std::uint16_t{2}}) {
            ASSERT_TRUE(mixer_.set_fader_muted(FaderId{fader}, false).has_value());
        }
    }

    // pa-engine 側の処理と、同じメモリにつないだホスト側を作る。
    std::shared_ptr<plugin_host::IsolatedPluginProcessor> isolate(
        audio_core::PluginProcessor& plugin) {
        auto memory = std::make_unique<plugin_host::FakeSharedBlockMemory>(
            plugin_host::IsolatedBlockChannel::required_bytes());
        auto channel = plugin_host::IsolatedBlockChannel::create(memory->bytes());
        EXPECT_TRUE(channel.has_value());
        server_.emplace(channel.value(), plugin);
        auto processor = plugin_host::IsolatedPluginProcessor::create(
            std::move(memory), std::make_unique<plugin_host::FakeBlockSignal>(),
            {plugin.layout(), plugin.latency_samples()});
        EXPECT_TRUE(processor.has_value());
        return processor.value();
    }

    // オーディオの周期ごとに 1 ブロックを処理する。host_keeps_up なら、ホストは次の周期までに処理を
    // 終える（依頼の後で serve_pending() を呼ぶ）。
    void render(std::size_t blocks, bool host_keeps_up) {
        std::vector<float> block(audio_core::kBlockSize * 2);
        for (std::size_t b = 0; b < blocks; ++b) {
            mixer_.render(audio_core::InterleavedBuffer{block, 2});
            if (host_keeps_up && server_) {
                (void)server_->serve_pending();
            }
            for (std::size_t i = 0; i < audio_core::kBlockSize; ++i) {
                left_.push_back(block[i * 2]);
            }
        }
        mixer_.collect_garbage();
    }

    // 出力のうち、無音でないサンプルの位置。
    [[nodiscard]] std::vector<std::size_t> audible_positions() const {
        std::vector<std::size_t> positions;
        for (std::size_t t = 0; t < left_.size(); ++t) {
            if (std::abs(left_[t]) > 1e-4F) {
                positions.push_back(t);
            }
        }
        return positions;
    }

    audio_core::Mixer mixer_;
    audio_core::GraphDescription graph_;
    std::shared_ptr<audio_core::PluginFault> fault_;
    std::optional<plugin_host::IsolatedBlockServer> server_;
    std::vector<float> left_;
};

TEST_F(PluginIsolationTest, CompensatesTheExtraBlockSoBothPathsMeetAtTheBus) {
    audio_core::FakePluginProcessor plugin(audio_core::PluginBusLayout{1, 1}, kPluginLatency);
    build(isolate(plugin), {kFirstImpulse});

    const auto report = audio_core::analyze_latency(graph_);
    ASSERT_TRUE(report.has_value());
    const std::size_t total = kPluginLatency + plugin_host::kIsolationDelaySamples;
    EXPECT_EQ(report.value().node_latency_samples[6], total);
    // 補正はプラグインを通らない側（ストリップ 5 → バス 6）にだけ入る。
    EXPECT_EQ(report.value().compensation_samples[4], total);
    EXPECT_EQ(report.value().compensation_samples[2], 0U);

    render(kFirstImpulse / audio_core::kBlockSize + 8, true);
    // 2 つの経路の音が同じサンプルで重なり、1 つのインパルス（振幅 2 倍）として出る。
    const auto positions = audible_positions();
    ASSERT_EQ(positions.size(), 1U);
    EXPECT_EQ(positions[0], kFirstImpulse + total);
    EXPECT_NEAR(left_[positions[0]], 2 * kAmplitude, 1e-4F);
    EXPECT_FALSE(fault_->raised());
}

TEST_F(PluginIsolationTest, InProcessPluginIsOneBlockEarlierThanIsolatedOne) {
    // 比べるための、同じプラグインをインプロセスで挿した場合。
    auto in_process = std::make_shared<audio_core::FakePluginProcessor>(
        audio_core::PluginBusLayout{1, 1}, kPluginLatency);
    build(in_process, {kFirstImpulse});
    render(kFirstImpulse / audio_core::kBlockSize + 8, false);
    const auto positions = audible_positions();
    ASSERT_EQ(positions.size(), 1U);
    EXPECT_EQ(positions[0], kFirstImpulse + kPluginLatency);
}

TEST_F(PluginIsolationTest, SilencesOnlyThePluginPathWhenHostStopsAndKeepsOthersPlaying) {
    audio_core::FakePluginProcessor plugin(audio_core::PluginBusLayout{1, 1}, kPluginLatency);
    const std::uint64_t second = kFirstImpulse * 2;
    build(isolate(plugin), {kFirstImpulse, second});
    const std::size_t total = kPluginLatency + plugin_host::kIsolationDelaySamples;

    // 最初のインパルスが出るまでは、ホストが間に合う。
    const std::size_t first_blocks = (kFirstImpulse + total) / audio_core::kBlockSize + 4;
    render(first_blocks, true);
    // ここからホストが止まる。続けて間に合わない上限のブロックで、ノードが失敗になる。
    render(plugin_host::kIsolatedMaxConsecutiveLateBlocks + 2, false);
    EXPECT_TRUE(fault_->raised());
    // 止まったホストは「応答なし」として知らせる（プラグインの失敗と区別する）。
    EXPECT_EQ(fault_->reason(), audio_core::PluginProcessStatus::kNotResponding);
    // 2 つ目のインパルスの後まで進める。
    render((second + total) / audio_core::kBlockSize + 8 - left_.size() / audio_core::kBlockSize,
           false);

    const auto positions = audible_positions();
    ASSERT_EQ(positions.size(), 2U);
    EXPECT_EQ(positions[0], kFirstImpulse + total);
    EXPECT_NEAR(left_[positions[0]], 2 * kAmplitude, 1e-4F);
    // 2 つ目は、プラグインを通らない経路の音だけが、同じ補正の遅れで出る（セッションは続く）。
    EXPECT_EQ(positions[1], second + total);
    EXPECT_NEAR(left_[positions[1]], kAmplitude, 1e-4F);

    // 失敗の印はグラフを作り直しても残り、プラグインの経路は無音のまま（読み込み直すまで戻さない）。
    ASSERT_TRUE(mixer_.apply_graph(graph_).has_value());
    EXPECT_TRUE(fault_->raised());
}

}  // namespace
}  // namespace vocroz
