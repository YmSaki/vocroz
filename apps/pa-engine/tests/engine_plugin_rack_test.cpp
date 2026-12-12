// SPDX-License-Identifier: AGPL-3.0-only
//
// EnginePluginRack の単体テスト。メッセージスレッドの代わりに、積んだ処理をテストが順に
// 実行するキューを使い、読み込みの結果の返し方と、インスタンスを破棄する時機（release() の後で、
// グラフが処理を手放してから、メッセージスレッドで）と、状態の復元と取り方を確かめる。

#include "engine_plugin_rack.h"

#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "fakes/fake_logger.h"
#include "fakes/fake_plugin_editor_host.h"
#include "fakes/fake_plugin_loader.h"
#include "fakes/fake_plugin_processor.h"

namespace vocroz::engine {
namespace {

namespace session = vocroz::session;

session::PluginDescription eq() {
    session::PluginDescription d;
    d.name = "EQ";
    d.identifier = "VST3-EQ-1";
    return d;
}

class EnginePluginRackTest : public ::testing::Test {
protected:
    /// 届いた結果 1 つ。
    struct Delivered {
        std::string insert_id;
        session::PluginLoadTicket ticket = 0;
        EnginePluginRack::LoadResult result;
    };

    EnginePluginRackTest() {
        // ローダーとエディターのホストは最初の読み込みでラックへ移るので、テストは生の
        // ポインターで観察する。
        loader_ = owned_loader_.get();
        in_process_loader_ = owned_in_process_loader_.get();
        editors_ = owned_editors_.get();
        rack_.emplace(EnginePluginRack::Ports{
            [this](EnginePluginRack::Task task) {
                if (!running_) {
                    return false;
                }
                tasks_.push_back(std::move(task));
                return true;
            },
            [this](session::PluginExecution execution) -> std::unique_ptr<session::PluginLoader> {
                return execution == session::PluginExecution::kInProcess
                           ? std::move(owned_in_process_loader_)
                           : std::move(owned_loader_);
            },
            [this]() -> std::unique_ptr<session::PluginEditorHost> {
                return std::move(owned_editors_);
            },
            [this](const std::string& insert_id, session::PluginLoadTicket ticket,
                   EnginePluginRack::LoadResult result) {
                delivered_.push_back(Delivered{insert_id, ticket, std::move(result)});
            },
            [this](const std::string& insert_id) { editor_failures_.push_back(insert_id); },
            [this](std::vector<session::SavedPluginState> states) {
                captured_.push_back(std::move(states));
            },
            logger_});
    }

    /// メッセージスレッドに積まれた処理をすべて実行する。
    void run_message_thread() {
        while (!tasks_.empty()) {
            auto task = std::move(tasks_.front());
            tasks_.pop_front();
            task();
        }
    }

    std::shared_ptr<audio_core::PluginProcessor> load_eq(const std::string& id,
                                                         session::PluginLoadTicket ticket) {
        rack_->load(id, ticket, eq(), {}, session::PluginExecution::kIsolated);
        run_message_thread();
        EXPECT_FALSE(delivered_.empty());
        auto result = std::move(delivered_.back().result);
        EXPECT_TRUE(result);
        return result ? std::move(result).value() : nullptr;
    }

    common::FakeLogger logger_;
    std::deque<EnginePluginRack::Task> tasks_;
    bool running_ = true;
    std::vector<Delivered> delivered_;
    std::vector<std::string> editor_failures_;
    std::vector<std::vector<session::SavedPluginState>> captured_;
    session::FakePluginLoader* loader_ = nullptr;
    session::FakePluginLoader* in_process_loader_ = nullptr;
    session::FakePluginEditorHost* editors_ = nullptr;
    std::unique_ptr<session::FakePluginLoader> owned_loader_ =
        std::make_unique<session::FakePluginLoader>(
            [] { return std::make_shared<audio_core::FakePluginProcessor>(); });
    std::unique_ptr<session::FakePluginLoader> owned_in_process_loader_ =
        std::make_unique<session::FakePluginLoader>(
            [] { return std::make_shared<audio_core::FakePluginProcessor>(); });
    std::unique_ptr<session::FakePluginEditorHost> owned_editors_ =
        std::make_unique<session::FakePluginEditorHost>();
    std::optional<EnginePluginRack> rack_;
};

TEST_F(EnginePluginRackTest, LoadsOnTheMessageThreadAndDeliversTheProcessor) {
    rack_->load("fx-1", 7, eq(), {}, session::PluginExecution::kIsolated);
    // 依頼しただけでは読み込まない（コントロールスレッドを止めない）。
    EXPECT_TRUE(delivered_.empty());
    run_message_thread();
    ASSERT_EQ(delivered_.size(), 1U);
    EXPECT_EQ(delivered_[0].insert_id, "fx-1");
    EXPECT_EQ(delivered_[0].ticket, 7U);
    ASSERT_TRUE(delivered_[0].result);
    EXPECT_NE(delivered_[0].result.value(), nullptr);
    EXPECT_EQ(loader_->loaded(), std::vector<std::string>{"VST3-EQ-1"});
}

TEST_F(EnginePluginRackTest, DeliversLoadFailures) {
    // 最初の読み込みでローダーを作るので、先に 1 回読み込んでから失敗させる。
    std::ignore = load_eq("fx-0", 1);
    loader_->fail_with(session::PluginLoadError::kUnsupportedLayout);
    rack_->load("fx-1", 2, eq(), {}, session::PluginExecution::kIsolated);
    run_message_thread();
    ASSERT_FALSE(delivered_.back().result);
    EXPECT_EQ(delivered_.back().result.error(), session::PluginLoadError::kUnsupportedLayout);
}

TEST_F(EnginePluginRackTest, DestroysAReleasedInstanceOnlyAfterTheGraphLetsGo) {
    auto processor = load_eq("fx-1", 1);
    EXPECT_EQ(loader_->alive(), 1);
    rack_->release("fx-1");
    run_message_thread();
    // グラフがまだ処理を持っているので、インスタンスは残す。
    EXPECT_EQ(loader_->alive(), 1);

    processor.reset();
    // 手放したことはメッセージスレッドへ積むだけで、その場では破棄しない。
    EXPECT_EQ(loader_->alive(), 1);
    run_message_thread();
    EXPECT_EQ(loader_->alive(), 0);
}

TEST_F(EnginePluginRackTest, KeepsAnInstanceTheGraphDroppedUntilReleased) {
    auto processor = load_eq("fx-1", 1);
    processor.reset();
    run_message_thread();
    EXPECT_EQ(loader_->alive(), 1);
    rack_->release("fx-1");
    run_message_thread();
    EXPECT_EQ(loader_->alive(), 0);
}

TEST_F(EnginePluginRackTest, ReloadingTheSameInsertKeepsTheInstancesApart) {
    auto first = load_eq("fx-1", 1);
    rack_->release("fx-1");
    auto second = load_eq("fx-1", 2);
    EXPECT_EQ(loader_->alive(), 2);
    // 前のインスタンスを手放しても、今のインスタンスは残る。
    first.reset();
    run_message_thread();
    EXPECT_EQ(loader_->alive(), 1);
    rack_->release("fx-1");
    second.reset();
    run_message_thread();
    EXPECT_EQ(loader_->alive(), 0);
}

TEST_F(EnginePluginRackTest, DestroyAllDestroysEverythingAndStopsPosting) {
    auto processor = load_eq("fx-1", 1);
    rack_->destroy_all();
    EXPECT_EQ(loader_->alive(), 0);
    // JUCE を終えた後にグラフが処理を手放しても、メッセージスレッドへは積まない。
    processor.reset();
    EXPECT_TRUE(tasks_.empty());
}

TEST_F(EnginePluginRackTest, ClosesTheEditorWhenReleased) {
    auto processor = load_eq("fx-1", 1);
    const auto closes = editors_->close_count();
    rack_->release("fx-1");
    run_message_thread();
    // グラフが処理を持っていても、外した挿入のエディターはすぐに閉じる。
    EXPECT_GT(editors_->close_count(), closes);
}

TEST_F(EnginePluginRackTest, ReportsLoadsWhenTheMessageThreadIsStopped) {
    running_ = false;
    rack_->load("fx-1", 1, eq(), {}, session::PluginExecution::kIsolated);
    EXPECT_TRUE(delivered_.empty());
    EXPECT_FALSE(logger_.entries().empty());
}

TEST_F(EnginePluginRackTest, OpensTheEditorOfALoadedInsert) {
    auto processor = load_eq("fx-1", 1);

    rack_->open_editor("fx-1", "EQ");
    run_message_thread();

    EXPECT_EQ(editors_->open_count(), 1U);
    EXPECT_TRUE(editor_failures_.empty());
}

TEST_F(EnginePluginRackTest, ReportsAnEditorThatCannotOpen) {
    auto processor = load_eq("fx-1", 1);
    editors_->fail_with(session::PluginEditorError::kOpenFailed);

    rack_->open_editor("fx-1", "EQ");
    run_message_thread();

    EXPECT_EQ(editors_->open_count(), 0U);
    EXPECT_EQ(editor_failures_, std::vector<std::string>{"fx-1"});
}

TEST_F(EnginePluginRackTest, DoesNotOpenTheEditorOfAReleasedInsert) {
    auto processor = load_eq("fx-1", 1);

    rack_->release("fx-1");
    rack_->open_editor("fx-1", "EQ");
    run_message_thread();

    EXPECT_EQ(editors_->open_count(), 0U);
    EXPECT_TRUE(editor_failures_.empty());
}

}  // namespace
}  // namespace vocroz::engine

namespace vocroz::engine {
namespace {

TEST_F(EnginePluginRackTest, RestoresTheSavedStateBeforeDelivering) {
    const std::vector<std::uint8_t> saved{1, 2, 3};
    rack_->load("fx-1", 1, eq(), saved, session::PluginExecution::kIsolated);
    run_message_thread();
    ASSERT_EQ(delivered_.size(), 1U);
    ASSERT_TRUE(delivered_[0].result);
    // 戻した状態は、取り直すとそのまま返る。
    rack_->capture_states({"fx-1"});
    run_message_thread();
    ASSERT_EQ(captured_.size(), 1U);
    EXPECT_EQ(captured_[0], (std::vector<session::SavedPluginState>{{"fx-1", "VST3-EQ-1", saved}}));
}

TEST_F(EnginePluginRackTest, UsesTheDefaultStateWhenTheSavedStateIsRejected) {
    std::ignore = load_eq("fx-0", 1);
    loader_->reject_states(true);
    const auto warnings = logger_.entries().size();
    rack_->load("fx-1", 2, eq(), std::vector<std::uint8_t>{9}, session::PluginExecution::kIsolated);
    run_message_thread();
    ASSERT_EQ(delivered_.size(), 2U);
    EXPECT_TRUE(delivered_[1].result);
    EXPECT_GT(logger_.entries().size(), warnings);
}

TEST_F(EnginePluginRackTest, CapturesOnlyLoadedInsertsThatAccept) {
    std::ignore = load_eq("fx-1", 1);
    std::ignore = load_eq("fx-2", 2);
    rack_->release("fx-2");
    rack_->capture_states({"fx-1", "fx-2", "fx-unknown"});
    // 依頼しただけでは取らない（コントロールスレッドを止めない）。
    EXPECT_TRUE(captured_.empty());
    run_message_thread();
    ASSERT_EQ(captured_.size(), 1U);
    ASSERT_EQ(captured_[0].size(), 1U);
    EXPECT_EQ(captured_[0][0].insert_id, "fx-1");

    // 状態を取れないプラグインは結果に入れず、結果は 1 回届ける。
    loader_->reject_states(true);
    rack_->capture_states({"fx-1"});
    run_message_thread();
    ASSERT_EQ(captured_.size(), 2U);
    EXPECT_TRUE(captured_[1].empty());
}

TEST_F(EnginePluginRackTest, CaptureAllTakesEveryLoadedInsertOnTheSpot) {
    std::ignore = load_eq("fx-1", 1);
    std::ignore = load_eq("fx-2", 2);
    const auto states = rack_->capture_all();
    ASSERT_EQ(states.size(), 2U);
    EXPECT_EQ(states[0].insert_id, "fx-1");
    EXPECT_EQ(states[1].plugin_id, "VST3-EQ-1");
}

TEST_F(EnginePluginRackTest, LoadsTrustedPluginsWithTheInProcessLoader) {
    rack_->load("fx-1", 1, eq(), {}, session::PluginExecution::kInProcess);
    run_message_thread();
    ASSERT_EQ(delivered_.size(), 1U);
    EXPECT_TRUE(delivered_[0].result);
    EXPECT_EQ(in_process_loader_->loaded(), std::vector<std::string>{"VST3-EQ-1"});
    // 同じラックで、信頼していないプラグインは別のローダー（アウトオブプロセス）で読み込む。
    rack_->load("fx-2", 2, eq(), {}, session::PluginExecution::kIsolated);
    run_message_thread();
    EXPECT_EQ(loader_->loaded(), std::vector<std::string>{"VST3-EQ-1"});
    EXPECT_EQ(in_process_loader_->loaded().size(), 1U);
}

TEST_F(EnginePluginRackTest, ReloadCarriesTheLiveStateIntoANewInstance) {
    rack_->load("fx-1", 1, eq(), std::vector<std::uint8_t>{1}, session::PluginExecution::kIsolated);
    run_message_thread();
    auto first = std::move(delivered_.back().result).value();

    // 最後に保存した状態より、今のインスタンスの状態を優先する。
    rack_->reload("fx-1", 2, eq(), std::vector<std::uint8_t>{7},
                  session::PluginExecution::kInProcess);
    run_message_thread();
    ASSERT_EQ(delivered_.size(), 2U);
    EXPECT_EQ(delivered_[1].ticket, 2U);
    ASSERT_TRUE(delivered_[1].result);
    EXPECT_EQ(in_process_loader_->loaded(), std::vector<std::string>{"VST3-EQ-1"});
    rack_->capture_states({"fx-1"});
    run_message_thread();
    ASSERT_EQ(captured_.size(), 1U);
    EXPECT_EQ(captured_[0], (std::vector<session::SavedPluginState>{
                                {"fx-1", "VST3-EQ-1", std::vector<std::uint8_t>{1}}}));

    // 前のインスタンスは、グラフが処理を手放してから破棄する。
    EXPECT_EQ(loader_->alive(), 1);
    first.reset();
    run_message_thread();
    EXPECT_EQ(loader_->alive(), 0);
    EXPECT_EQ(in_process_loader_->alive(), 1);
}

TEST_F(EnginePluginRackTest, ReloadFallsBackToTheSavedStateWhenTheLiveStateIsUnavailable) {
    auto first = load_eq("fx-1", 1);
    // 落ちたホストのように、今のインスタンスから状態を取れない。
    loader_->reject_states(true);
    rack_->reload("fx-1", 2, eq(), std::vector<std::uint8_t>{7},
                  session::PluginExecution::kInProcess);
    run_message_thread();
    ASSERT_EQ(delivered_.size(), 2U);
    ASSERT_TRUE(delivered_[1].result);
    rack_->capture_states({"fx-1"});
    run_message_thread();
    ASSERT_EQ(captured_.size(), 1U);
    EXPECT_EQ(captured_[0], (std::vector<session::SavedPluginState>{
                                {"fx-1", "VST3-EQ-1", std::vector<std::uint8_t>{7}}}));
}

TEST_F(EnginePluginRackTest, ReloadOfAnInsertThatNeverLoadedJustLoads) {
    std::ignore = load_eq("fx-0", 1);
    loader_->fail_with(session::PluginLoadError::kHostLost);
    rack_->load("fx-1", 2, eq(), {}, session::PluginExecution::kIsolated);
    run_message_thread();
    ASSERT_FALSE(delivered_.back().result);

    rack_->reload("fx-1", 3, eq(), std::vector<std::uint8_t>{5},
                  session::PluginExecution::kInProcess);
    run_message_thread();
    ASSERT_EQ(delivered_.size(), 3U);
    EXPECT_EQ(delivered_[2].ticket, 3U);
    EXPECT_TRUE(delivered_[2].result);
}

}  // namespace
}  // namespace vocroz::engine
