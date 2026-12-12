// SPDX-License-Identifier: AGPL-3.0-only
//
// UpdateGate のテスト。pa-updater の終了コードごとに UI へ送る状態と通知、更新のコマンドの
// Ack と Reject（セッション中の適用の拒否を含む）、それ以外のメッセージの素通しを、
// フェイクのランチャーと経路で確かめる。

#include "update_gate.h"

#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/control_protocol/json_codec.h"
#include "vocroz/update/updater_exit_code.h"

#include "fakes/fake_clock.h"
#include "fakes/fake_message_channel.h"
#include "fakes/fake_updater_launcher.h"

namespace vocroz::pa_desktop {
namespace {

namespace cp = control_protocol;

class RecordingListener final : public cp::MessageListener {
public:
    void on_message(std::string_view message) override {
        messages.emplace_back(message);
    }
    void on_closed() override {
        ++closed;
    }
    std::vector<std::string> messages;
    int closed = 0;
};

std::string command(std::string request_id, cp::Revision revision, cp::DiscreteCommandBody body,
                    std::string entity_id = "update") {
    return cp::encode_ui_to_engine(cp::DiscreteCommand{.request_id = std::move(request_id),
                                                       .entity_id = std::move(entity_id),
                                                       .expected_revision = revision,
                                                       .body = std::move(body)});
}

std::string session_updated(cp::SessionState state) {
    cp::SessionUpdated event;
    event.session.entity_id = "session";
    event.session.state = state;
    return cp::encode_engine_to_ui(event);
}

std::string client_updated(cp::ClientState state) {
    cp::ClientUpdated event;
    event.client.entity_id = "client";
    event.client.client_state = state;
    return cp::encode_engine_to_ui(event);
}

class UpdateGateTest : public ::testing::Test {
protected:
    UpdateGateTest() {
        gate.set_listener(&engine);
    }

    /// UI に送ったメッセージをデコードして返す。
    std::vector<cp::EngineToUiMessage> sent_to_ui() {
        std::vector<cp::EngineToUiMessage> messages;
        for (const auto& text : ui.sent()) {
            auto decoded = cp::decode_engine_to_ui(text);
            EXPECT_TRUE(decoded) << text;
            if (decoded) {
                messages.push_back(std::move(decoded).value());
            }
        }
        return messages;
    }

    /// UI に最後に送った更新の状態。
    std::optional<cp::UpdateInfo> last_update() {
        std::optional<cp::UpdateInfo> last;
        for (const auto& message : sent_to_ui()) {
            if (const auto* event = std::get_if<cp::UpdateUpdated>(&message)) {
                last = event->update;
            }
        }
        return last;
    }

    /// UI に送った通知の code。
    std::vector<std::string> notices() {
        std::vector<std::string> codes;
        for (const auto& message : sent_to_ui()) {
            if (const auto* notice = std::get_if<cp::Notice>(&message)) {
                codes.push_back(notice->code);
            }
        }
        return codes;
    }

    /// 起動時の自動の確認を、指定の終了コードで終わらせる。
    void finish_startup_check(int code, std::string output = {}) {
        gate.tick();
        launcher.finish(code, std::move(output));
        gate.tick();
    }

    cp::FakeMessageChannel ui;
    common::FakeClock clock;
    update::fakes::FakeUpdaterLauncher launcher;
    int applying_calls = 0;
    UpdateGate gate{ui, launcher, clock, /*automatic_checks=*/true, [this] { ++applying_calls; }};
    RecordingListener engine;
};

TEST_F(UpdateGateTest, StartupCheckShowsCheckingThenUpToDateWithoutANotice) {
    gate.tick();
    ASSERT_TRUE(last_update());
    EXPECT_EQ(last_update()->entity_id, "update");
    EXPECT_EQ(last_update()->state, cp::UpdateState::kChecking);

    launcher.finish(update::kUpdaterExitOk);
    gate.tick();
    EXPECT_EQ(last_update()->state, cp::UpdateState::kIdle);
    EXPECT_EQ(last_update()->last_check, cp::UpdateCheckResult::kUpToDate);
    EXPECT_FALSE(last_update()->available_version);
    EXPECT_TRUE(notices().empty());
}

TEST_F(UpdateGateTest, StagedUpdateShowsTheVersionAndNotifiesOnce) {
    finish_startup_check(update::kUpdaterExitUpdateStaged, "1.0.1\r\n");
    EXPECT_EQ(last_update()->available_version, "1.0.1");
    EXPECT_EQ(last_update()->last_check, cp::UpdateCheckResult::kAvailable);
    ASSERT_EQ(notices(), std::vector<std::string>{"update_available"});

    // 24 時間後の確認で同じ版が見つかっても、知らせ直さない。
    clock.advance(update::kAutomaticCheckInterval);
    finish_startup_check(update::kUpdaterExitUpdateStaged, "1.0.1\n");
    EXPECT_EQ(notices().size(), 1U);
}

TEST_F(UpdateGateTest, RejectedAndFailedAutomaticChecksAreShownButNotNotified) {
    finish_startup_check(update::kUpdaterExitRejected);
    EXPECT_EQ(last_update()->last_check, cp::UpdateCheckResult::kRejected);
    clock.advance(update::kAutomaticCheckInterval);
    finish_startup_check(update::kUpdaterExitFatal);
    EXPECT_EQ(last_update()->last_check, cp::UpdateCheckResult::kFailed);
    EXPECT_TRUE(notices().empty());
}

TEST_F(UpdateGateTest, ManualCheckIsAcknowledgedAndItsResultIsNotified) {
    finish_startup_check(update::kUpdaterExitOk);
    const auto revision = last_update()->revision;

    ui.deliver(command("u-1", revision, cp::CheckUpdate{}));
    bool acked = false;
    for (const auto& message : sent_to_ui()) {
        if (const auto* ack = std::get_if<cp::Ack>(&message)) {
            acked = ack->request_id == "u-1" && ack->applied_revision == revision + 1;
        }
    }
    EXPECT_TRUE(acked);
    EXPECT_EQ(last_update()->state, cp::UpdateState::kChecking);

    launcher.finish(update::kUpdaterExitOk);
    gate.tick();
    EXPECT_EQ(notices(), std::vector<std::string>{"update_up_to_date"});

    ui.deliver(command("u-2", last_update()->revision, cp::CheckUpdate{}));
    launcher.finish(update::kUpdaterExitFatal);
    gate.tick();
    EXPECT_EQ(notices().back(), "update_check_failed");

    // 更新のコマンドはエンジンに渡さない。
    EXPECT_TRUE(engine.messages.empty());
}

TEST_F(UpdateGateTest, ApplyIsRejectedUntilTheSessionStateIsKnownToBeIdle) {
    finish_startup_check(update::kUpdaterExitUpdateStaged, "1.0.1\n");
    const auto revision = last_update()->revision;
    const auto rejected = [this](const std::string& request_id) {
        for (const auto& message : sent_to_ui()) {
            if (const auto* reject = std::get_if<cp::Reject>(&message);
                reject != nullptr && reject->request_id == request_id) {
                return reject->error_code == cp::ErrorCode::kInvalidState;
            }
        }
        return false;
    };

    // スナップショットが届くまでは、セッションの有無がわからないので適用しない。
    ui.deliver(command("a-1", revision, cp::ApplyUpdate{}));
    EXPECT_TRUE(rejected("a-1"));

    EXPECT_TRUE(gate.send(session_updated(cp::SessionState::kActive)));
    ui.deliver(command("a-2", revision, cp::ApplyUpdate{}));
    EXPECT_TRUE(rejected("a-2"));

    // セッションがあれば、参加者がいなくても本番中とみなす（pa-engine のミューテックスと同じ）。
    EXPECT_TRUE(gate.send(session_updated(cp::SessionState::kReady)));
    ui.deliver(command("a-3", revision, cp::ApplyUpdate{}));
    EXPECT_TRUE(rejected("a-3"));
    EXPECT_EQ(launcher.apply_starts, 0);
    EXPECT_EQ(applying_calls, 0);

    EXPECT_TRUE(gate.send(session_updated(cp::SessionState::kIdle)));
    ui.deliver(command("a-4", revision, cp::ApplyUpdate{}));
    EXPECT_EQ(launcher.apply_starts, 1);
    EXPECT_EQ(applying_calls, 1);
    EXPECT_EQ(last_update()->state, cp::UpdateState::kApplying);
}

TEST_F(UpdateGateTest, ApplyIsRejectedAgainAfterTheEngineIsDetached) {
    finish_startup_check(update::kUpdaterExitUpdateStaged, "1.0.1\n");
    EXPECT_TRUE(gate.send(session_updated(cp::SessionState::kIdle)));
    gate.on_engine_detached();
    ui.deliver(command("a-1", last_update()->revision, cp::ApplyUpdate{}));
    EXPECT_EQ(launcher.apply_starts, 0);
}

TEST_F(UpdateGateTest, ClientModeAppliesOnlyWhileDisconnected) {
    finish_startup_check(update::kUpdaterExitUpdateStaged, "1.0.1\n");
    const auto revision = last_update()->revision;
    EXPECT_TRUE(gate.send(client_updated(cp::ClientState::kConnected)));
    ui.deliver(command("a-1", revision, cp::ApplyUpdate{}));
    EXPECT_EQ(launcher.apply_starts, 0);

    EXPECT_TRUE(gate.send(client_updated(cp::ClientState::kDisconnected)));
    ui.deliver(command("a-2", revision, cp::ApplyUpdate{}));
    EXPECT_EQ(launcher.apply_starts, 1);
}

TEST_F(UpdateGateTest, ApplyLaunchFailureIsAnEngineError) {
    finish_startup_check(update::kUpdaterExitUpdateStaged, "1.0.1\n");
    EXPECT_TRUE(gate.send(session_updated(cp::SessionState::kIdle)));
    launcher.can_start_apply = false;
    ui.deliver(command("a-1", last_update()->revision, cp::ApplyUpdate{}));
    const auto messages = sent_to_ui();
    const auto* reject = std::get_if<cp::Reject>(&messages.back());
    ASSERT_NE(reject, nullptr);
    EXPECT_EQ(reject->error_code, cp::ErrorCode::kEngineError);
    EXPECT_EQ(applying_calls, 0);
}

TEST_F(UpdateGateTest, RejectsStaleRevisionAndUpdateCommandsForOtherEntities) {
    finish_startup_check(update::kUpdaterExitOk);
    ui.deliver(command("c-1", last_update()->revision + 5, cp::CheckUpdate{}));
    ui.deliver(command("c-2", 0, cp::CheckUpdate{}, "session"));
    ui.deliver(command("c-3", last_update()->revision, cp::SetMasterMute{true}));
    std::vector<cp::ErrorCode> codes;
    for (const auto& message : sent_to_ui()) {
        if (const auto* reject = std::get_if<cp::Reject>(&message)) {
            codes.push_back(reject->error_code);
        }
    }
    EXPECT_EQ(codes,
              (std::vector<cp::ErrorCode>{cp::ErrorCode::kRevisionConflict,
                                          cp::ErrorCode::kNotFound, cp::ErrorCode::kInvalidState}));
    EXPECT_EQ(launcher.check_starts, 1);
    EXPECT_TRUE(engine.messages.empty());
}

TEST_F(UpdateGateTest, ForwardsOtherMessagesAndAnswersHelloWithTheUpdateState) {
    const auto mute = command("m-1", 3, cp::SetMasterMute{true}, "master");
    ui.deliver(mute);
    ui.deliver("not json");
    const auto hello = cp::encode_ui_to_engine(cp::Hello{});
    ui.deliver(hello);
    EXPECT_EQ(engine.messages, (std::vector<std::string>{mute, "not json", hello}));
    ASSERT_TRUE(last_update());
    EXPECT_EQ(last_update()->state, cp::UpdateState::kIdle);

    const auto event = session_updated(cp::SessionState::kIdle);
    EXPECT_TRUE(gate.send(event));
    EXPECT_EQ(ui.sent().back(), event);

    ui.close();
    EXPECT_EQ(engine.closed, 1);
}

TEST_F(UpdateGateTest, DetachesFromTheUiChannelWhenDestroyed) {
    cp::FakeMessageChannel other;
    {
        const UpdateGate scoped{other, launcher, clock, false, [] {}};
        EXPECT_NE(other.current_listener(), nullptr);
    }
    EXPECT_EQ(other.current_listener(), nullptr);
}

}  // namespace
}  // namespace vocroz::pa_desktop
