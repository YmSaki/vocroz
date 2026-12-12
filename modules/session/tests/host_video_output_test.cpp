// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機のセッションの映像の外部出力（entity video_output。docs/adr/0046-video-architecture.md）の
// 単体テスト。起動時の STOPPED と保存した設定と passphrase の復元、止めている間だけの設定と
// passphrase の変更と保存（passphrase は SecretStore にだけ置き、UI とログに出さない）、宛先と
// passphrase がそろうまで始めないこと、開始、停止、接続テストの求めと pa-video からの知らせの反映、
// 止めてすぐに始め直したときの古い知らせの見分け、映像のプロセスの異常終了での停止、送信中の
// キャンバスの変更の拒否を確かめる。

#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/session/host_session.h"

#include "fakes/fake_clock.h"
#include "fakes/fake_external_output_control.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_media_library.h"
#include "fakes/fake_media_player_control.h"
#include "fakes/fake_midi_input_control.h"
#include "fakes/fake_mixer_control.h"
#include "fakes/fake_output_device_control.h"
#include "fakes/fake_peer_link.h"
#include "fakes/fake_playout_control.h"
#include "fakes/fake_plugin_rack.h"
#include "fakes/fake_plugin_scan_control.h"
#include "fakes/fake_recorder_control.h"
#include "fakes/fake_rendezvous_client.h"
#include "fakes/fake_secret_store.h"
#include "fakes/fake_secure_random.h"
#include "fakes/fake_settings_store.h"
#include "fakes/fake_ui_event_sink.h"
#include "fakes/fake_video_process_control.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::ErrorCode;
using cp::VideoOutputResult;
using cp::VideoOutputState;
using cp::VideoProcessState;
using Request = FakeVideoProcessControl::StreamRequest;

class HostVideoOutputTest : public ::testing::Test {
protected:
    HostSession& session() {
        if (!session_) {
            session_.emplace(
                HostSession::Config{},
                HostSession::Ports{ui_, mixer_, outputs_, peers_, rendezvous_, settings_, random_,
                                   clock_, logger_, playout_, external_output_, secrets_, plugins_,
                                   plugin_scan_, recorder_, media_player_, media_library_,
                                   video_process_, midi_inputs_});
            session_->start();
            session_->handle_ui_message(cp::Hello{});
        }
        return *session_;
    }

    // 最後に送られた T のうち、pred を満たすもの。
    template <typename T, typename Pred>
    std::optional<T> last(Pred pred) {
        for (auto it = ui_.messages().rbegin(); it != ui_.messages().rend(); ++it) {
            if (const auto* m = std::get_if<T>(&*it); m && pred(*m)) {
                return *m;
            }
        }
        return std::nullopt;
    }

    cp::VideoInfo video() {
        session();
        const auto updated = last<cp::VideoUpdated>([](const auto&) { return true; });
        EXPECT_TRUE(updated);
        return updated ? updated->video : cp::VideoInfo{};
    }

    cp::VideoOutput output() {
        session();
        const auto updated = last<cp::VideoOutputUpdated>([](const auto&) { return true; });
        EXPECT_TRUE(updated);
        return updated ? updated->output : cp::VideoOutput{};
    }

    // 宛先と passphrase を設定し、映像のプロセスが動いている状態にする。
    void configure() {
        cp::VideoOutputConfig config;
        config.host = "obs.example";
        config.port = 10080;
        config.latency_ms = 200;
        config.key_length = cp::VideoOutputKeyLength::kAes256;
        config.stream_id = "#!::r=live/stage";
        ASSERT_TRUE(command("video_output", cp::SetVideoOutputConfig{config}));
        ASSERT_TRUE(command("video_output", cp::SetVideoOutputPassphrase{kPassphrase}));
        run_process();
    }

    void run_process() {
        video_process_.set_state(VideoProcessState::kRunning);
        session().on_video_process_state(VideoProcessState::kRunning);
    }

    void report(video::StreamEvent event,
                std::optional<video::StreamFailure> failure = std::nullopt) {
        session().on_video_stream_report(video::VideoStreamReport{event, failure});
    }

    static constexpr const char* kPassphrase = "correct horse battery";

    std::optional<cp::Notice> notice(const std::string& code) {
        return last<cp::Notice>([&code](const auto& m) { return m.code == code; });
    }

    // entity の今の revision（UI が表示している値）。
    cp::Revision revision_of(const std::string& entity_id) {
        if (entity_id == "video") {
            return video().revision;
        }
        if (entity_id == "video_output") {
            return output().revision;
        }
        return 0;
    }

    // 離散コマンドを送り、Ack なら revision、Reject なら std::nullopt を返す。
    std::optional<cp::Revision> command(const std::string& entity_id, cp::DiscreteCommandBody body,
                                        std::optional<cp::Revision> expected = std::nullopt) {
        session();
        const auto request_id = "r" + std::to_string(++request_number_);
        session().handle_ui_message(cp::DiscreteCommand{
            request_id, entity_id, expected.value_or(revision_of(entity_id)), std::move(body)});
        last_reject_.reset();
        if (const auto ack =
                last<cp::Ack>([&](const auto& m) { return m.request_id == request_id; })) {
            return ack->applied_revision;
        }
        if (const auto rej =
                last<cp::Reject>([&](const auto& m) { return m.request_id == request_id; })) {
            last_reject_ = rej->error_code;
            return std::nullopt;
        }
        ADD_FAILURE() << "応答がない: " << request_id;
        return std::nullopt;
    }

    FakeUiEventSink ui_;
    FakeMixerControl mixer_;
    FakeOutputDeviceControl outputs_;
    FakePlayoutControl playout_;
    FakePeerLink peers_;
    FakeRendezvousClient rendezvous_;
    FakeSettingsStore settings_;
    FakeSecureRandom random_;
    FakeExternalOutputControl external_output_;
    FakeSecretStore secrets_;
    FakePluginRack plugins_;
    FakePluginScanControl plugin_scan_;
    FakeRecorderControl recorder_;
    FakeMediaPlayerControl media_player_;
    FakeMediaLibrary media_library_;
    FakeVideoProcessControl video_process_;
    FakeMidiInputControl midi_inputs_;
    common::FakeClock clock_;
    common::FakeLogger logger_;
    std::optional<HostSession> session_;
    int request_number_ = 0;
    std::optional<ErrorCode> last_reject_;
};

TEST_F(HostVideoOutputTest, StartsStoppedAndIsSentOnHello) {
    const auto info = output();
    EXPECT_EQ(info.entity_id, "video_output");
    EXPECT_EQ(info.revision, 1U);
    EXPECT_EQ(info.state, VideoOutputState::kStopped);
    EXPECT_FALSE(info.passphrase_configured);
    EXPECT_EQ(info.config, cp::VideoOutputConfig{});
    EXPECT_EQ(info.last_result, std::nullopt);
}

TEST_F(HostVideoOutputTest, RestoresSavedConfigAndPassphraseButStaysStopped) {
    HostSettings saved;
    saved.video_output.host = "192.0.2.5";
    saved.video_output.stream_id = "stage";
    settings_.host() = saved;
    const std::string passphrase = kPassphrase;
    secrets_.put(SecretSlot::kVideoOutputPassphrase,
                 std::vector<std::uint8_t>(passphrase.begin(), passphrase.end()));
    const auto info = output();
    EXPECT_EQ(info.config, saved.video_output);
    EXPECT_TRUE(info.passphrase_configured);
    EXPECT_EQ(info.state, VideoOutputState::kStopped);
    EXPECT_TRUE(video_process_.stream_requests.empty());
}

TEST_F(HostVideoOutputTest, DropsASavedPassphraseThatIsNotValid) {
    secrets_.put(SecretSlot::kVideoOutputPassphrase, {'s', 'h', 'o', 'r', 't'});
    EXPECT_FALSE(output().passphrase_configured);
}

TEST_F(HostVideoOutputTest, SavesConfigAndPassphraseWithoutExposingThePassphrase) {
    configure();
    const auto info = output();
    EXPECT_EQ(info.config.host, "obs.example");
    EXPECT_TRUE(info.passphrase_configured);
    ASSERT_TRUE(settings_.host());
    EXPECT_EQ(settings_.host()->video_output, info.config);
    const auto stored = secrets_.stored(SecretSlot::kVideoOutputPassphrase);
    ASSERT_TRUE(stored);
    EXPECT_EQ(std::string(stored->begin(), stored->end()), kPassphrase);
    for (const auto& entry : logger_.entries()) {
        EXPECT_EQ(entry.message.find(kPassphrase), std::string::npos) << entry.message;
    }
}

TEST_F(HostVideoOutputTest, RejectsInvalidConfigAndPassphrase) {
    cp::VideoOutputConfig config;
    config.host = "bad\nhost";
    EXPECT_FALSE(command("video_output", cp::SetVideoOutputConfig{config}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(command("video_output", cp::SetVideoOutputPassphrase{"has\ttab-in-it"}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(command("video", cp::SetVideoOutputRunning{true}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
}

TEST_F(HostVideoOutputTest, DoesNotStartWithoutDestinationOrPassphrase) {
    run_process();
    EXPECT_FALSE(command("video_output", cp::SetVideoOutputRunning{true}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    EXPECT_FALSE(command("video_output", cp::TestVideoOutput{}));
    cp::VideoOutputConfig config;
    config.host = "obs.example";
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputConfig{config}));
    // passphrase がなければ平文になるので始めない。
    EXPECT_FALSE(command("video_output", cp::SetVideoOutputRunning{true}));
    EXPECT_TRUE(video_process_.stream_requests.empty());
}

TEST_F(HostVideoOutputTest, StartConnectsAndBecomesRunningWhenThePeerAccepts) {
    configure();
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
    EXPECT_EQ(output().state, VideoOutputState::kConnecting);
    ASSERT_EQ(video_process_.stream_requests, std::vector<Request>{Request::kStart});
    const auto& target = *video_process_.last_stream_target;
    EXPECT_EQ(target.host, "obs.example");
    EXPECT_EQ(target.port, 10080);
    EXPECT_EQ(target.latency_ms, 200U);
    EXPECT_EQ(target.key_length, video::StreamKeyLength::kAes256);
    EXPECT_EQ(target.stream_id, "#!::r=live/stage");
    EXPECT_EQ(target.passphrase, kPassphrase);
    report(video::StreamEvent::kStarted);
    EXPECT_EQ(output().state, VideoOutputState::kRunning);
    EXPECT_EQ(output().last_result, VideoOutputResult::kOk);
    // 送信中は設定も passphrase も変えられない。
    EXPECT_FALSE(command("video_output", cp::SetVideoOutputPassphrase{kPassphrase}));
    EXPECT_FALSE(command("video_output", cp::TestVideoOutput{}));
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{false}));
    EXPECT_EQ(output().state, VideoOutputState::kStopped);
    EXPECT_EQ(video_process_.stream_requests,
              (std::vector<Request>{Request::kStart, Request::kStop}));
}

TEST_F(HostVideoOutputTest, FailuresStopTheOutputWithAReasonAndNotice) {
    configure();
    const struct {
        video::StreamFailure failure;
        VideoOutputResult result;
        const char* notice;
    } cases[] = {
        {video::StreamFailure::kResolveFailed, VideoOutputResult::kResolveFailed,
         "video_output_resolve_failed"},
        {video::StreamFailure::kConnectFailed, VideoOutputResult::kConnectFailed,
         "video_output_connect_failed"},
        {video::StreamFailure::kRejected, VideoOutputResult::kRejected, "video_output_rejected"},
        {video::StreamFailure::kConnectionLost, VideoOutputResult::kConnectionLost,
         "video_output_connection_lost"},
        {video::StreamFailure::kEncoderUnavailable, VideoOutputResult::kEncoderUnavailable,
         "video_output_encoder_unavailable"},
        {video::StreamFailure::kDeviceLost, VideoOutputResult::kDeviceLost, "video_output_failed"},
    };
    for (const auto& c : cases) {
        ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
        report(video::StreamEvent::kFailed, c.failure);
        EXPECT_EQ(output().state, VideoOutputState::kStopped) << c.notice;
        EXPECT_EQ(output().last_result, c.result) << c.notice;
        const auto n = notice(c.notice);
        ASSERT_TRUE(n) << c.notice;
        EXPECT_EQ(n->severity, cp::NoticeSeverity::kWarning);
    }
}

TEST_F(HostVideoOutputTest, IgnoresReportsOfAStartThatWasStoppedBeforeRestarting) {
    configure();
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{false}));
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
    // 1 つ目の開始の知らせ（取り消した開始の kStopped）は、2 つ目の求めを止めない。
    report(video::StreamEvent::kStopped);
    EXPECT_EQ(output().state, VideoOutputState::kConnecting);
    report(video::StreamEvent::kStarted);
    EXPECT_EQ(output().state, VideoOutputState::kRunning);
    report(video::StreamEvent::kFailed, video::StreamFailure::kConnectionLost);
    EXPECT_EQ(output().state, VideoOutputState::kStopped);
    EXPECT_EQ(output().last_result, VideoOutputResult::kConnectionLost);
}

TEST_F(HostVideoOutputTest, IgnoresAFailureThatArrivesAfterStopping) {
    configure();
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
    report(video::StreamEvent::kStarted);
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{false}));
    ui_.clear();
    report(video::StreamEvent::kFailed, video::StreamFailure::kConnectionLost);
    EXPECT_FALSE(notice("video_output_connection_lost"));
    EXPECT_FALSE(last<cp::VideoOutputUpdated>([](const auto&) { return true; }));
}

TEST_F(HostVideoOutputTest, ConnectionTestReportsTheResult) {
    configure();
    ASSERT_TRUE(command("video_output", cp::TestVideoOutput{}));
    EXPECT_EQ(output().state, VideoOutputState::kTesting);
    EXPECT_EQ(video_process_.stream_requests, std::vector<Request>{Request::kTest});
    // テスト中は始められない。
    EXPECT_FALSE(command("video_output", cp::SetVideoOutputRunning{true}));
    report(video::StreamEvent::kTestSucceeded);
    EXPECT_EQ(output().state, VideoOutputState::kStopped);
    EXPECT_EQ(output().last_result, VideoOutputResult::kOk);
    ASSERT_TRUE(notice("video_output_test_succeeded"));
    ASSERT_TRUE(command("video_output", cp::TestVideoOutput{}));
    report(video::StreamEvent::kTestFailed, video::StreamFailure::kRejected);
    EXPECT_EQ(output().state, VideoOutputState::kStopped);
    EXPECT_EQ(output().last_result, VideoOutputResult::kRejected);
    ASSERT_TRUE(notice("video_output_rejected"));
}

TEST_F(HostVideoOutputTest, ProcessFailureStopsTheOutputAndDoesNotResume) {
    configure();
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
    report(video::StreamEvent::kStarted);
    video_process_.set_state(VideoProcessState::kStarting);
    session().on_video_process_state(VideoProcessState::kStarting);
    EXPECT_EQ(output().state, VideoOutputState::kStopped);
    EXPECT_EQ(output().last_result, VideoOutputResult::kProcessFailed);
    ASSERT_TRUE(notice("video_output_process_failed"));
    // 起動し直しても自動では始めない。
    run_process();
    EXPECT_EQ(output().state, VideoOutputState::kStopped);
    EXPECT_EQ(video_process_.stream_requests, std::vector<Request>{Request::kStart});
    // 届かなかった知らせを待たず、次の開始の知らせを受け付ける。
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
    report(video::StreamEvent::kStarted);
    EXPECT_EQ(output().state, VideoOutputState::kRunning);
}

TEST_F(HostVideoOutputTest, StartWhileTheProcessIsStartingWaitsForIt) {
    configure();
    video_process_.set_state(VideoProcessState::kStarting);
    session().on_video_process_state(VideoProcessState::kStarting);
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
    EXPECT_EQ(output().state, VideoOutputState::kConnecting);
    // 起動の途中の起動し直しは失敗ではない（求めは VideoProcessControl が覚えている）。
    session().on_video_process_state(VideoProcessState::kStarting);
    EXPECT_EQ(output().state, VideoOutputState::kConnecting);
    session().on_video_process_state(VideoProcessState::kFailed);
    EXPECT_EQ(output().state, VideoOutputState::kStopped);
    EXPECT_EQ(output().last_result, VideoOutputResult::kProcessFailed);
}

TEST_F(HostVideoOutputTest, StartFailsWhenTheVideoProcessCannotRun) {
    configure();
    video_process_.set_state(VideoProcessState::kFailed);
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
    EXPECT_EQ(output().state, VideoOutputState::kStopped);
    EXPECT_EQ(output().last_result, VideoOutputResult::kProcessFailed);
    // 映像のプロセスを用意できていない（起動を求めても STOPPED のまま）ときも同じ。
    video_process_.set_state(VideoProcessState::kStopped);
    ASSERT_TRUE(command("video_output", cp::TestVideoOutput{}));
    EXPECT_EQ(output().state, VideoOutputState::kStopped);
    EXPECT_TRUE(video_process_.stream_requests.empty());
}

TEST_F(HostVideoOutputTest, CanvasCannotChangeWhileStreaming) {
    configure();
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{true}));
    EXPECT_FALSE(command("video", cp::SetVideoCanvas{cp::VideoCanvas{1280, 720, 30}}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    ASSERT_TRUE(command("video_output", cp::SetVideoOutputRunning{false}));
    EXPECT_TRUE(command("video", cp::SetVideoCanvas{cp::VideoCanvas{1280, 720, 30}}));
}

}  // namespace
}  // namespace vocroz::session
