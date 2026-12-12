// SPDX-License-Identifier: AGPL-3.0-only
//
// DiagnosticsGate のテスト。診断レポートのコマンドの Ack と Reject（作成中、revision の競合、
// 違う entity）、作成用のスレッドへの受け渡し、作り終えたときの状態と通知、レポートに渡す
// 接続とデバイスの説明に名前が入らないこと、それ以外のメッセージの素通しを確かめる。
// 作成用のスレッドの代わりに、渡された処理をテストが好きな時点で実行する。

#include "diagnostics_gate.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/control_protocol/json_codec.h"

#include "fakes/fake_message_channel.h"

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

std::string create_command(std::string request_id, cp::Revision revision,
                           std::string entity_id = "diagnostics") {
    return cp::encode_ui_to_engine(cp::DiscreteCommand{.request_id = std::move(request_id),
                                                       .entity_id = std::move(entity_id),
                                                       .expected_revision = revision,
                                                       .body = cp::CreateDiagnosticReport{}});
}

class DiagnosticsGateTest : public ::testing::Test {
protected:
    DiagnosticsGateTest() {
        gate.set_listener(&engine);
    }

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

    template <typename T>
    std::vector<T> sent_of() {
        std::vector<T> out;
        for (const auto& message : sent_to_ui()) {
            if (const auto* typed = std::get_if<T>(&message)) {
                out.push_back(*typed);
            }
        }
        return out;
    }

    std::optional<cp::DiagnosticsInfo> last_info() {
        const auto events = sent_of<cp::DiagnosticsUpdated>();
        if (events.empty()) {
            return std::nullopt;
        }
        return events.back().diagnostics;
    }

    /// 作成用のスレッドに渡された処理を実行する。
    void run_background() {
        ASSERT_EQ(background.size(), 1U);
        auto job = std::move(background.front());
        background.clear();
        job();
    }

    cp::FakeMessageChannel ui;
    std::vector<std::function<void()>> background;
    std::vector<std::vector<std::string>> report_inputs;
    std::optional<std::filesystem::path> report_result = std::filesystem::path{"report.txt"};
    DiagnosticsGate gate{
        ui, DiagnosticsGateHooks{
                .make_report =
                    [this](const std::vector<std::string>& lines) {
                        report_inputs.push_back(lines);
                        return report_result;
                    },
                .run_in_background =
                    [this](std::function<void()> job) { background.push_back(std::move(job)); }}};
    RecordingListener engine;
};

TEST_F(DiagnosticsGateTest, HelloIsForwardedAndAnsweredWithTheIdleState) {
    ui.deliver(cp::encode_ui_to_engine(cp::Hello{}));
    ASSERT_EQ(engine.messages.size(), 1U);
    const auto info = last_info();
    ASSERT_TRUE(info);
    EXPECT_EQ(info->entity_id, "diagnostics");
    EXPECT_EQ(info->revision, 0U);
    EXPECT_EQ(info->state, cp::DiagnosticsState::kIdle);
}

TEST_F(DiagnosticsGateTest, AcceptsCreationAndRunsItInTheBackground) {
    ui.deliver(create_command("r-1", 0));

    const auto acks = sent_of<cp::Ack>();
    ASSERT_EQ(acks.size(), 1U);
    EXPECT_EQ(acks[0].request_id, "r-1");
    EXPECT_EQ(acks[0].applied_revision, 1U);
    EXPECT_EQ(last_info()->state, cp::DiagnosticsState::kCreating);
    // コマンドは奥（エンジン）へは渡さず、作る処理はまだ動いていない。
    EXPECT_TRUE(engine.messages.empty());
    EXPECT_TRUE(report_inputs.empty());
    ASSERT_EQ(background.size(), 1U);

    run_background();
    EXPECT_EQ(report_inputs.size(), 1U);
    // 作り終えたことは tick() で知らせる。
    EXPECT_EQ(last_info()->state, cp::DiagnosticsState::kCreating);
    gate.tick();
    EXPECT_EQ(last_info()->state, cp::DiagnosticsState::kIdle);
    EXPECT_EQ(last_info()->revision, 2U);
    const auto notices = sent_of<cp::Notice>();
    ASSERT_EQ(notices.size(), 1U);
    EXPECT_EQ(notices[0].code, "diagnostic_report_created");
    EXPECT_EQ(notices[0].severity, cp::NoticeSeverity::kInfo);
    EXPECT_TRUE(notices[0].params.empty());
}

TEST_F(DiagnosticsGateTest, RejectsASecondRequestWhileCreating) {
    ui.deliver(create_command("r-1", 0));
    ui.deliver(create_command("r-2", 1));
    const auto rejects = sent_of<cp::Reject>();
    ASSERT_EQ(rejects.size(), 1U);
    EXPECT_EQ(rejects[0].request_id, "r-2");
    EXPECT_EQ(rejects[0].error_code, cp::ErrorCode::kInvalidState);
    EXPECT_EQ(background.size(), 1U);
}

TEST_F(DiagnosticsGateTest, AcceptsAgainAfterTheReportIsDone) {
    ui.deliver(create_command("r-1", 0));
    run_background();
    gate.tick();
    ui.deliver(create_command("r-2", 2));
    EXPECT_EQ(sent_of<cp::Ack>().size(), 2U);
    EXPECT_EQ(background.size(), 1U);
}

TEST_F(DiagnosticsGateTest, RejectsAStaleRevision) {
    ui.deliver(create_command("r-1", 7));
    const auto rejects = sent_of<cp::Reject>();
    ASSERT_EQ(rejects.size(), 1U);
    EXPECT_EQ(rejects[0].error_code, cp::ErrorCode::kRevisionConflict);
    EXPECT_TRUE(background.empty());
}

TEST_F(DiagnosticsGateTest, RejectsTheCommandOnAnotherEntity) {
    ui.deliver(create_command("r-1", 0, "session"));
    const auto rejects = sent_of<cp::Reject>();
    ASSERT_EQ(rejects.size(), 1U);
    EXPECT_EQ(rejects[0].error_code, cp::ErrorCode::kNotFound);
    EXPECT_TRUE(engine.messages.empty());
    EXPECT_TRUE(background.empty());
}

TEST_F(DiagnosticsGateTest, ReportsAFailureAsAWarning) {
    report_result.reset();
    ui.deliver(create_command("r-1", 0));
    run_background();
    gate.tick();
    const auto notices = sent_of<cp::Notice>();
    ASSERT_EQ(notices.size(), 1U);
    EXPECT_EQ(notices[0].code, "diagnostic_report_failed");
    EXPECT_EQ(notices[0].severity, cp::NoticeSeverity::kWarning);
    EXPECT_EQ(last_info()->state, cp::DiagnosticsState::kIdle);
}

TEST_F(DiagnosticsGateTest, ForwardsOtherCommandsToTheEngine) {
    const auto mute =
        cp::encode_ui_to_engine(cp::DiscreteCommand{.request_id = "r-1",
                                                    .entity_id = "master",
                                                    .expected_revision = 0,
                                                    .body = cp::SetMasterMute{.muted = true}});
    ui.deliver(mute);
    ASSERT_EQ(engine.messages.size(), 1U);
    EXPECT_EQ(engine.messages[0], mute);
    EXPECT_TRUE(ui.sent().empty());
}

TEST_F(DiagnosticsGateTest, DescribesHostStateWithoutNames) {
    cp::SessionUpdated event;
    event.session.entity_id = "session";
    event.session.name = "山田家の合奏";
    event.session.state = cp::SessionState::kActive;
    event.session.output_device_state = cp::OutputDeviceState::kOpen;
    event.session.output_device_name = "山田のヘッドホン";
    event.session.output_device_id = "speaker-1";
    event.session.output_devices = {{"speaker-1", "山田のヘッドホン"}, {"speaker-2", "Speakers"}};
    ASSERT_TRUE(gate.send(cp::encode_engine_to_ui(event)));
    // 奥からのメッセージはそのまま UI に渡す。
    EXPECT_EQ(ui.sent().size(), 1U);

    ui.deliver(create_command("r-1", 0));
    run_background();
    ASSERT_EQ(report_inputs.size(), 1U);
    std::string joined;
    for (const auto& line : report_inputs[0]) {
        joined += line + "\n";
    }
    EXPECT_NE(joined.find("セッション: ACTIVE"), std::string::npos) << joined;
    EXPECT_NE(joined.find("出力デバイス: OPEN、選べる数 2"), std::string::npos) << joined;
    EXPECT_EQ(joined.find("山田"), std::string::npos) << joined;
    EXPECT_EQ(joined.find("Speakers"), std::string::npos) << joined;
}

TEST_F(DiagnosticsGateTest, NotesThatTheEngineIsDetached) {
    cp::SessionUpdated event;
    event.session.entity_id = "session";
    ASSERT_TRUE(gate.send(cp::encode_engine_to_ui(event)));
    gate.on_engine_detached();
    ui.deliver(create_command("r-1", 0));
    run_background();
    ASSERT_EQ(report_inputs.size(), 1U);
    ASSERT_FALSE(report_inputs[0].empty());
    EXPECT_NE(report_inputs[0][0].find("pa-engine: 接続していません"), std::string::npos);
}

TEST_F(DiagnosticsGateTest, DescribesClientStateWithoutNames) {
    cp::ClientUpdated event;
    event.client.entity_id = "client";
    event.client.client_state = cp::ClientState::kConnected;
    event.client.session_name = "山田家の合奏";
    event.client.input_devices = {{"mic-1", "山田のマイク"}};
    event.client.selected_input_id = "mic-1";
    ASSERT_TRUE(gate.send(cp::encode_engine_to_ui(event)));

    ui.deliver(create_command("r-1", 0));
    run_background();
    ASSERT_EQ(report_inputs.size(), 1U);
    std::string joined;
    for (const auto& line : report_inputs[0]) {
        joined += line + "\n";
    }
    EXPECT_NE(joined.find("子機: CONNECTED"), std::string::npos) << joined;
    EXPECT_NE(joined.find("入力デバイス: 選択 あり"), std::string::npos) << joined;
    EXPECT_EQ(joined.find("山田"), std::string::npos) << joined;
}

TEST_F(DiagnosticsGateTest, PassesClosingOfTheUiThrough) {
    ui.close();
    EXPECT_EQ(engine.closed, 1);
}

}  // namespace
}  // namespace vocroz::pa_desktop
