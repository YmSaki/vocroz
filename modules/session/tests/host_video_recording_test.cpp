// SPDX-License-Identifier: AGPL-3.0-only
//
// 親機のセッションの番組の映像の録画（entity
// video_recorder。docs/adr/0046-video-architecture.md）の 単体テスト。起動時の
// STOPPED、開始でのテイクのフォルダと映像のプロセスの起動、映像のプロセスからの
// 知らせ（止まった、失敗した）の反映と通知、映像のプロセスの異常終了での停止と復旧の依頼、録画中の
// キャンバスの変更の拒否、復旧の結果の通知を確かめる。

#include <optional>
#include <string>
#include <utility>
#include <variant>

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
using cp::VideoProcessState;
using cp::VideoRecorderResult;
using cp::VideoRecorderState;

class HostVideoRecordingTest : public ::testing::Test {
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

    cp::VideoRecorder recorder() {
        session();
        const auto updated = last<cp::VideoRecorderUpdated>([](const auto&) { return true; });
        EXPECT_TRUE(updated);
        return updated ? updated->recorder : cp::VideoRecorder{};
    }

    // 最後に求めた録画のファイル（フェイクが返したもの）。
    std::string recording_path() {
        const auto& folders = video_process_.recording_folders;
        EXPECT_FALSE(folders.empty());
        return folders.empty() ? std::string{}
                               : folders.back() + "/" + *recorder().take + "/01-Program.mp4";
    }

    // 録音の設定のメディアフォルダ（UI のスナップショットに載る値）。
    std::string recorder_settings_folder() {
        session();
        const auto snapshot = last<cp::MixerSnapshotEvent>([](const auto&) { return true; });
        EXPECT_TRUE(snapshot);
        return snapshot ? snapshot->snapshot.recorder.config.folder : std::string{};
    }

    std::optional<cp::Notice> notice(const std::string& code) {
        return last<cp::Notice>([&code](const auto& m) { return m.code == code; });
    }

    std::optional<cp::VideoSource> source(const std::string& id) {
        const auto updated =
            last<cp::VideoSourceUpdated>([&id](const auto& m) { return m.source.entity_id == id; });
        return updated ? std::optional{updated->source} : std::nullopt;
    }

    std::optional<cp::VideoScene> scene_of(const std::string& id) {
        const auto updated =
            last<cp::VideoSceneUpdated>([&id](const auto& m) { return m.scene.entity_id == id; });
        return updated ? std::optional{updated->scene} : std::nullopt;
    }

    // entity の今の revision（UI が表示している値）。
    cp::Revision revision_of(const std::string& entity_id) {
        if (entity_id == "video") {
            return video().revision;
        }
        if (entity_id == "video_recorder") {
            return recorder().revision;
        }
        if (const auto s = source(entity_id)) {
            return s->revision;
        }
        if (const auto s = scene_of(entity_id)) {
            return s->revision;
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

TEST_F(HostVideoRecordingTest, StartsStoppedAndIsSentOnHello) {
    const auto info = recorder();
    EXPECT_EQ(info.entity_id, "video_recorder");
    EXPECT_EQ(info.revision, 1U);
    EXPECT_EQ(info.state, VideoRecorderState::kStopped);
    EXPECT_EQ(info.take, std::nullopt);
    EXPECT_EQ(info.last_result, std::nullopt);
}

TEST_F(HostVideoRecordingTest, StartCreatesATakeAndStartsTheVideoProcess) {
    const auto revision = command("video_recorder", cp::SetVideoRecording{true});
    ASSERT_TRUE(revision);
    EXPECT_EQ(*revision, 2U);
    EXPECT_EQ(video_process_.starts(), 1);
    ASSERT_EQ(video_process_.recording_folders.size(), 1U);
    // テイクのフォルダはメディアフォルダ（録音の設定）の下に作る。
    EXPECT_EQ(video_process_.recording_folders[0], recorder_settings_folder());
    const auto info = recorder();
    EXPECT_EQ(info.state, VideoRecorderState::kRecording);
    EXPECT_EQ(info.take, "20261212-101501");
    EXPECT_EQ(info.last_result, std::nullopt);
    // 同じ状態を求めても何もしない。
    EXPECT_EQ(command("video_recorder", cp::SetVideoRecording{true}), revision);
    EXPECT_EQ(video_process_.recording_folders.size(), 1U);
}

TEST_F(HostVideoRecordingTest, StopIsAcknowledgedAndTheResultArrivesWhenTheFileIsClosed) {
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{true}));
    const auto path = recording_path();
    const auto stopped = command("video_recorder", cp::SetVideoRecording{false});
    ASSERT_TRUE(stopped);
    EXPECT_EQ(video_process_.recording_stops, 1);
    EXPECT_EQ(recorder().state, VideoRecorderState::kStopped);
    EXPECT_EQ(recorder().last_result, std::nullopt);
    session().on_video_recording_report(
        video::VideoRecordingReport{path, video::RecordingEvent::kStopped, std::nullopt});
    EXPECT_EQ(recorder().last_result, VideoRecorderResult::kOk);
    EXPECT_GT(recorder().revision, *stopped);
    EXPECT_EQ(recorder().take, "20261212-101501");
}

TEST_F(HostVideoRecordingTest, FailureStopsRecordingWithAReasonAndANotice) {
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{true}));
    const auto path = recording_path();
    // ほかの録画の知らせは無視する。
    session().on_video_recording_report(
        video::VideoRecordingReport{"C:/elsewhere/01-Program.mp4", video::RecordingEvent::kFailed,
                                    video::RecordingFailure::kDiskFull});
    EXPECT_EQ(recorder().state, VideoRecorderState::kRecording);
    session().on_video_recording_report(
        video::VideoRecordingReport{path, video::RecordingEvent::kStarted, std::nullopt});
    EXPECT_EQ(recorder().state, VideoRecorderState::kRecording);
    session().on_video_recording_report(video::VideoRecordingReport{
        path, video::RecordingEvent::kFailed, video::RecordingFailure::kDiskFull});
    EXPECT_EQ(recorder().state, VideoRecorderState::kStopped);
    EXPECT_EQ(recorder().last_result, VideoRecorderResult::kDiskFull);
    const auto n = notice("video_recording_disk_full");
    ASSERT_TRUE(n);
    EXPECT_EQ(n->severity, cp::NoticeSeverity::kWarning);
    EXPECT_EQ(n->params.at("take"), "20261212-101501");
    // 録画の失敗では音声の側に何もしない（映像のプロセスへの依頼だけ）。
    EXPECT_TRUE(video_process_.recoveries.empty());
}

TEST_F(HostVideoRecordingTest, EachFailureHasItsOwnNotice) {
    struct Case {
        video::RecordingFailure failure;
        VideoRecorderResult result;
        const char* code;
    };
    const Case cases[] = {
        {video::RecordingFailure::kWriteStalled, VideoRecorderResult::kWriteStalled,
         "video_recording_write_stalled"},
        {video::RecordingFailure::kEncoderUnavailable, VideoRecorderResult::kEncoderUnavailable,
         "video_recording_encoder_unavailable"},
        {video::RecordingFailure::kWriteFailed, VideoRecorderResult::kWriteFailed,
         "video_recording_failed"},
        {video::RecordingFailure::kEncodeFailed, VideoRecorderResult::kEncodeFailed,
         "video_recording_failed"},
        {video::RecordingFailure::kDeviceLost, VideoRecorderResult::kDeviceLost,
         "video_recording_failed"},
    };
    for (const auto& c : cases) {
        ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{true}));
        session().on_video_recording_report(video::VideoRecordingReport{
            recording_path(), video::RecordingEvent::kFailed, c.failure});
        EXPECT_EQ(recorder().last_result, c.result);
        EXPECT_TRUE(notice(c.code)) << c.code;
    }
}

TEST_F(HostVideoRecordingTest, FolderFailureKeepsStoppedAndAcceptsTheCommand) {
    video_process_.recording_error = VideoRecorderResult::kFolderUnavailable;
    const auto revision = command("video_recorder", cp::SetVideoRecording{true});
    ASSERT_TRUE(revision);
    EXPECT_EQ(recorder().state, VideoRecorderState::kStopped);
    EXPECT_EQ(recorder().last_result, VideoRecorderResult::kFolderUnavailable);
    EXPECT_EQ(recorder().take, std::nullopt);
    EXPECT_TRUE(notice("video_recording_folder_unavailable"));
}

TEST_F(HostVideoRecordingTest, FailedVideoProcessCannotRecord) {
    video_process_.set_state(VideoProcessState::kFailed);
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{true}));
    EXPECT_TRUE(video_process_.recording_folders.empty());
    EXPECT_EQ(recorder().last_result, VideoRecorderResult::kProcessFailed);
    EXPECT_TRUE(notice("video_recording_process_failed"));
}

TEST_F(HostVideoRecordingTest, StartingTheProcessForTheRecordingIsNotAFailure) {
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{true}));
    session().on_video_process_state(VideoProcessState::kStarting);
    session().on_video_process_state(VideoProcessState::kRunning);
    EXPECT_EQ(recorder().state, VideoRecorderState::kRecording);
}

TEST_F(HostVideoRecordingTest, ProcessCrashStopsRecordingAndAsksForRecovery) {
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{true}));
    const auto path = recording_path();
    session().on_video_process_state(VideoProcessState::kStarting);
    session().on_video_process_state(VideoProcessState::kRunning);
    // 異常終了からの起動し直し。
    session().on_video_process_state(VideoProcessState::kStarting);
    EXPECT_EQ(recorder().state, VideoRecorderState::kStopped);
    EXPECT_EQ(recorder().last_result, VideoRecorderResult::kProcessFailed);
    EXPECT_TRUE(notice("video_recording_process_failed"));
    EXPECT_EQ(video_process_.recoveries, std::vector<std::string>{path});
    // 遅れて届いた知らせは無視する。
    session().on_video_recording_report(
        video::VideoRecordingReport{path, video::RecordingEvent::kStopped, std::nullopt});
    EXPECT_EQ(recorder().last_result, VideoRecorderResult::kProcessFailed);
}

TEST_F(HostVideoRecordingTest, CrashWhileClosingAlsoAsksForRecovery) {
    video_process_.set_state(VideoProcessState::kRunning);
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{true}));
    const auto path = recording_path();
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{false}));
    session().on_video_process_state(VideoProcessState::kFailed);
    EXPECT_EQ(recorder().last_result, VideoRecorderResult::kProcessFailed);
    EXPECT_EQ(video_process_.recoveries, std::vector<std::string>{path});
}

TEST_F(HostVideoRecordingTest, ProcessThatNeverRanFailsWithoutRecovery) {
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{true}));
    session().on_video_process_state(VideoProcessState::kStarting);
    session().on_video_process_state(VideoProcessState::kFailed);
    EXPECT_EQ(recorder().last_result, VideoRecorderResult::kProcessFailed);
    EXPECT_TRUE(video_process_.recoveries.empty());
}

TEST_F(HostVideoRecordingTest, CanvasCannotChangeWhileRecording) {
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{true}));
    EXPECT_FALSE(command("video", cp::SetVideoCanvas{cp::VideoCanvas{1280, 720, 30}}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
    ASSERT_TRUE(command("video_recorder", cp::SetVideoRecording{false}));
    EXPECT_TRUE(command("video", cp::SetVideoCanvas{cp::VideoCanvas{1280, 720, 30}}));
}

TEST_F(HostVideoRecordingTest, RecordingCommandOnlyTargetsTheVideoRecorder) {
    EXPECT_FALSE(command("video", cp::SetVideoRecording{true}));
    EXPECT_EQ(last_reject_, ErrorCode::kInvalidState);
}

TEST_F(HostVideoRecordingTest, RecoveryResultsAreNoticed) {
    session().on_video_recovery_report(video::VideoRecoveryReport{
        "C:/Media/20261211-200000/01-Program.mp4", video::RecoveryOutcome::kTruncated});
    const auto recovered = notice("video_recording_recovered");
    ASSERT_TRUE(recovered);
    EXPECT_EQ(recovered->severity, cp::NoticeSeverity::kInfo);
    EXPECT_EQ(recovered->params.at("take"), "20261211-200000");
    session().on_video_recovery_report(video::VideoRecoveryReport{
        R"(C:\Media\20261211-210000\01-Program.mp4)", video::RecoveryOutcome::kUnreadable});
    const auto lost = notice("video_recording_unrecoverable");
    ASSERT_TRUE(lost);
    EXPECT_EQ(lost->severity, cp::NoticeSeverity::kWarning);
    EXPECT_EQ(lost->params.at("take"), "20261211-210000");
}

TEST_F(HostVideoRecordingTest, StartupRecoveryStartsTheVideoProcessAndAsksForEachFile) {
    session();
    const auto before = video_process_.starts();
    session().recover_video_recordings(
        {"C:/Media/20261211-200000/01-Program.mp4", "", "C:/Media/20261211-210000/01-Program.mp4"});
    EXPECT_EQ(video_process_.starts(), before + 1);
    // 録画のファイルの形でないパスは送らない。
    EXPECT_EQ(video_process_.recoveries,
              (std::vector<std::string>{"C:/Media/20261211-200000/01-Program.mp4",
                                        "C:/Media/20261211-210000/01-Program.mp4"}));
}

TEST_F(HostVideoRecordingTest, StartupRecoveryWithNothingToRecoverLeavesTheProcessStopped) {
    session();
    const auto before = video_process_.starts();
    session().recover_video_recordings({});
    EXPECT_EQ(video_process_.starts(), before);
    EXPECT_TRUE(video_process_.recoveries.empty());
}

TEST_F(HostVideoRecordingTest, MediaFolderFollowsTheRecorderSettings) {
    EXPECT_EQ(session().media_folder(), recorder_settings_folder());
}

}  // namespace
}  // namespace vocroz::session
