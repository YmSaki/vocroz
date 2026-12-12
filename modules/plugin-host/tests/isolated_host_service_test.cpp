// SPDX-License-Identifier: AGPL-3.0-only
//
// IsolatedHostService（pa-plugin-host の中身）の検証。フェイクのローダーとエディターのホストを
// 注入し、依頼の行への返事、読み込んだプラグインで共有メモリのブロックを処理すること、状態と
// エディターの依頼、読めない行と順序の誤りの扱いを確かめる。pa-engine 側はこのプロセスの中で
// 本物の名前付きの共有メモリと合図を作り、IsolatedPluginProcessor で回す。

#include "vocroz/plugin_host/isolated_host_service.h"

#include <atomic>
#include <memory>
#include <string>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/plugin_host/factories.h"
#include "vocroz/plugin_host/isolated_block_channel.h"
#include "vocroz/plugin_host/isolated_plugin_processor.h"

#include "fakes/fake_plugin_editor_host.h"
#include "fakes/fake_plugin_loader.h"
#include "fakes/fake_plugin_processor.h"
#include "support/drive_processor.h"
#include "support/unique_object_name.h"

namespace vocroz::plugin_host {
namespace {

constexpr float kGain = 0.5F;
constexpr std::size_t kLatency = 32;

session::PluginDescription sample_plugin() {
    session::PluginDescription plugin;
    plugin.name = "Gain";
    plugin.file_path = "/plugins/gain.vst3";
    plugin.identifier = "gain";
    return plugin;
}

class IsolatedHostServiceTest : public ::testing::Test {
protected:
    IsolatedHostServiceTest()
        : loader_([] {
              return std::make_shared<audio_core::FakePluginProcessor>(
                  audio_core::PluginBusLayout{2, 2}, kLatency, kGain);
          }),
          service_({loader_, editors_, [this](std::string_view line) { lines_.emplace_back(line); },
                    [this](const std::function<void()>& body) {
                        ++threads_started_;
                        body();
                    }}) {}

    // pa-engine の側の共有メモリと合図を作り、読み込みを依頼して返事を返す。
    HostReply load(const session::PluginDescription& plugin = sample_plugin()) {
        memory_name_ = unique_object_name("svc-m");
        signal_name_ = unique_object_name("svc-s");
        auto memory = make_shared_block_memory(memory_name_, IsolatedBlockChannel::required_bytes(),
                                               SharedObjectMode::kCreate);
        auto signal = make_block_signal(signal_name_, SharedObjectMode::kCreate);
        EXPECT_TRUE(memory && signal);
        EXPECT_TRUE(IsolatedBlockChannel::create(memory.value()->bytes()).has_value());
        memory_ = std::move(memory).value();
        signal_ = std::move(signal).value();
        return send({1, HostLoadRequest{plugin, memory_name_, signal_name_}});
    }

    HostReply send(const HostRequest& request) {
        lines_.clear();
        service_.handle_line(serialize_host_request(request));
        EXPECT_EQ(lines_.size(), 1U);
        auto reply = parse_host_reply(lines_.empty() ? std::string{} : lines_.back());
        EXPECT_TRUE(reply.has_value());
        return reply.has_value() ? reply.value() : HostReply{};
    }

    session::FakePluginLoader loader_;
    session::FakePluginEditorHost editors_;
    std::vector<std::string> lines_;
    std::atomic<int> threads_started_{0};
    std::string memory_name_;
    std::string signal_name_;
    std::unique_ptr<SharedBlockMemory> memory_;
    std::unique_ptr<BlockSignal> signal_;
    IsolatedHostService service_;  // 破棄で処理のスレッドを止めるので、最後に宣言する
};

TEST_F(IsolatedHostServiceTest, LoadsAndReportsLayoutAndLatency) {
    const HostReply reply = load();
    EXPECT_EQ(reply.id, 1U);
    const auto* loaded = std::get_if<HostLoadedReply>(&reply.body);
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->layout.input_channels, 2U);
    EXPECT_EQ(loaded->layout.output_channels, 2U);
    EXPECT_EQ(loaded->latency_samples, kLatency);
    EXPECT_TRUE(service_.is_serving());
    service_.stop();
    // 処理のスレッドの本体は、注入した関数を通して 1 回だけ実行する（MMCSS の登録のため）。
    EXPECT_EQ(threads_started_.load(), 1);
}

TEST_F(IsolatedHostServiceTest, ProcessesBlocksFromTheSharedMemory) {
    const HostReply reply = load();
    const auto* loaded = std::get_if<HostLoadedReply>(&reply.body);
    ASSERT_NE(loaded, nullptr);
    auto processor = IsolatedPluginProcessor::create(
        std::move(memory_), std::move(signal_),
        IsolatedPluginProcessor::Config{loaded->layout, loaded->latency_samples});
    ASSERT_TRUE(processor.has_value());
    const DriveResult result = drive_processor(*processor.value(), kGain, 500);
    EXPECT_TRUE(result.saw_expected);
    EXPECT_FALSE(result.failed);
    service_.stop();
    EXPECT_FALSE(service_.is_serving());
}

TEST_F(IsolatedHostServiceTest, ReportsLoaderFailureWithItsReason) {
    loader_.fail_with(session::PluginLoadError::kUnsupportedLayout);
    const HostReply reply = load();
    const auto* failed = std::get_if<HostLoadFailedReply>(&reply.body);
    ASSERT_NE(failed, nullptr);
    EXPECT_EQ(failed->error, session::PluginLoadError::kUnsupportedLayout);
    EXPECT_FALSE(service_.is_serving());
}

TEST_F(IsolatedHostServiceTest, FailsLoadWhenSharedObjectsAreMissing) {
    const HostReply reply = send({1, HostLoadRequest{sample_plugin(), unique_object_name("none-m"),
                                                     unique_object_name("none-s")}});
    EXPECT_TRUE(std::holds_alternative<HostLoadFailedReply>(reply.body));
    // 共有メモリを開けなければ、プラグインは読み込まない。
    EXPECT_TRUE(loader_.loaded().empty());
}

TEST_F(IsolatedHostServiceTest, RefusesASecondLoad) {
    ASSERT_TRUE(std::holds_alternative<HostLoadedReply>(load().body));
    const HostReply again = send({2, HostLoadRequest{sample_plugin(), memory_name_, signal_name_}});
    EXPECT_TRUE(std::holds_alternative<HostLoadFailedReply>(again.body));
    EXPECT_EQ(loader_.loaded().size(), 1U);
}

TEST_F(IsolatedHostServiceTest, SavesAndRestoresState) {
    ASSERT_TRUE(std::holds_alternative<HostLoadedReply>(load().body));
    const std::vector<std::uint8_t> state = {1, 2, 3, 250};
    EXPECT_TRUE(
        std::holds_alternative<HostDoneReply>(send({2, HostRestoreStateRequest{state}}).body));
    const HostReply saved = send({3, HostSaveStateRequest{}});
    EXPECT_EQ(saved.id, 3U);
    const auto* reply = std::get_if<HostStateReply>(&saved.body);
    ASSERT_NE(reply, nullptr);
    EXPECT_EQ(reply->state, state);
}

TEST_F(IsolatedHostServiceTest, FailsStateRequestsBeforeLoad) {
    EXPECT_TRUE(std::holds_alternative<HostFailedReply>(send({1, HostSaveStateRequest{}}).body));
    EXPECT_TRUE(
        std::holds_alternative<HostFailedReply>(send({2, HostRestoreStateRequest{{1}}}).body));
    EXPECT_TRUE(
        std::holds_alternative<HostFailedReply>(send({3, HostOpenEditorRequest{"x"}}).body));
}

TEST_F(IsolatedHostServiceTest, OpensEditorAndNoticesWhenOperatorClosesIt) {
    ASSERT_TRUE(std::holds_alternative<HostLoadedReply>(load().body));
    EXPECT_TRUE(
        std::holds_alternative<HostDoneReply>(send({2, HostOpenEditorRequest{"Gain"}}).body));
    EXPECT_EQ(editors_.open_count(), 1U);

    lines_.clear();
    service_.poll_editor();
    EXPECT_TRUE(lines_.empty());

    editors_.close_all();  // オペレーターがウィンドウを閉じた
    service_.poll_editor();
    ASSERT_EQ(lines_.size(), 1U);
    auto notice = parse_host_reply(lines_.back());
    ASSERT_TRUE(notice.has_value());
    EXPECT_TRUE(std::holds_alternative<HostEditorClosedNotice>(notice.value().body));

    lines_.clear();
    service_.poll_editor();
    EXPECT_TRUE(lines_.empty());
}

TEST_F(IsolatedHostServiceTest, ClosesEditorOnRequest) {
    ASSERT_TRUE(std::holds_alternative<HostLoadedReply>(load().body));
    ASSERT_TRUE(
        std::holds_alternative<HostDoneReply>(send({2, HostOpenEditorRequest{"Gain"}}).body));
    EXPECT_TRUE(std::holds_alternative<HostDoneReply>(send({3, HostCloseEditorRequest{}}).body));
    EXPECT_EQ(editors_.open_count(), 0U);
    // 依頼で閉じたときは知らせない。
    lines_.clear();
    service_.poll_editor();
    EXPECT_TRUE(lines_.empty());
}

TEST_F(IsolatedHostServiceTest, IgnoresUnreadableLines) {
    service_.handle_line("not json");
    service_.handle_line(R"({"version":99,"id":1,"type":"save_state"})");
    EXPECT_TRUE(lines_.empty());
}

TEST_F(IsolatedHostServiceTest, StopClosesEditorAndReleasesPlugin) {
    ASSERT_TRUE(std::holds_alternative<HostLoadedReply>(load().body));
    ASSERT_TRUE(
        std::holds_alternative<HostDoneReply>(send({2, HostOpenEditorRequest{"Gain"}}).body));
    service_.stop();
    EXPECT_EQ(editors_.open_count(), 0U);
    EXPECT_EQ(loader_.alive(), 0);
    service_.stop();  // 2 回目は何もしない
}

}  // namespace
}  // namespace vocroz::plugin_host
