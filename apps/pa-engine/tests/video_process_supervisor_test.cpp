// SPDX-License-Identifier: AGPL-3.0-only
//
// VideoProcessSupervisor の単体テスト（docs/adr/0046-video-architecture.md）。
// 起動と hello での RUNNING、heartbeat の途切れ（ハング）と異常終了の後の自動の再起動、
// 5 分に 3 回を超えたら FAILED にして知らせること、オペレーターの操作での起動し直し、
// 終了の求めを、フェイクのプロセスと時計で確かめる。

#include "video_process_supervisor.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/video/link_codec.h"

#include "fakes/fake_clock.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_message_channel.h"

namespace vocroz::engine {
namespace {

namespace cp = control_protocol;
using namespace std::chrono_literals;
using cp::VideoProcessState;

// テストが終了とハングを起こせるプロセス。
struct FakeProcessState {
    bool exited = false;
    bool terminated = false;
    // shutdown を受け取ったら自分で終わるか（ハングしていれば終わらない）。
    bool exits_on_wait = true;
    int waits = 0;
};

class FakeVideoProcess final : public VideoProcess {
public:
    explicit FakeVideoProcess(std::shared_ptr<FakeProcessState> state) : state_(std::move(state)) {}

    bool has_exited() override {
        return state_->exited;
    }
    bool wait_for_exit(std::chrono::milliseconds /*timeout*/) override {
        ++state_->waits;
        if (state_->exits_on_wait) {
            state_->exited = true;
        }
        return state_->exited;
    }
    void terminate() override {
        state_->terminated = true;
        state_->exited = true;
    }

private:
    std::shared_ptr<FakeProcessState> state_;
};

class FakeVideoProcessLauncher final : public VideoProcessLauncher {
public:
    common::Result<std::unique_ptr<VideoProcess>, VideoLaunchError> launch() override {
        if (fail_with) {
            return common::make_unexpected(*fail_with);
        }
        processes.push_back(std::make_shared<FakeProcessState>());
        return std::unique_ptr<VideoProcess>{std::make_unique<FakeVideoProcess>(processes.back())};
    }

    std::optional<VideoLaunchError> fail_with;
    std::vector<std::shared_ptr<FakeProcessState>> processes;
};

class VideoProcessSupervisorTest : public ::testing::Test {
protected:
    VideoProcessSupervisorTest()
        : supervisor_(
              VideoProcessSupervisor::Ports{
                  launcher_, link_, clock_, logger_,
                  [this](const std::string& folder)
                      -> common::Result<session::VideoRecordingTarget, cp::VideoRecorderResult> {
                      if (target_error_) {
                          return common::make_unexpected(*target_error_);
                      }
                      return session::VideoRecordingTarget{
                          "20261212-101500", folder + "/20261212-101500/01-Program.mp4"};
                  }},
              VideoProcessSupervisor::Listener{
                  [this](VideoProcessState state) { states_.push_back(state); },
                  [this] { ++failed_notices_; },
                  [this](const std::string& id, video::SourceStatusEvent event) {
                      source_events_.emplace_back(id, event);
                  },
                  [this](const video::VideoRecordingReport& report) {
                      recording_reports_.push_back(report);
                  },
                  [this](const video::VideoRecoveryReport& report) {
                      recovery_reports_.push_back(report);
                  },
                  [this](const video::VideoStreamReport& report) {
                      stream_reports_.push_back(report);
                  }}) {}

    void hello(std::uint32_t version = video::kLinkProtocolVersion) {
        supervisor_.on_link_message(video::encode_video_to_engine(video::VideoHello{version}));
    }

    void heartbeat() {
        supervisor_.on_link_message(video::encode_video_to_engine(video::VideoHeartbeat{++seq_}));
    }

    // heartbeat を送り続けながら時間を進める。
    void run_healthy_for(std::chrono::milliseconds duration) {
        for (auto elapsed = 0ms; elapsed < duration; elapsed += video::kHeartbeatInterval) {
            clock_.advance(video::kHeartbeatInterval);
            heartbeat();
            supervisor_.tick();
        }
    }

    // 起動して接続させる。
    void start_running() {
        supervisor_.ensure_started();
        hello();
        ASSERT_EQ(supervisor_.state(), VideoProcessState::kRunning);
    }

    // 今のプロセスを異常終了させ、周期処理で気付かせる。
    void crash_current() {
        launcher_.processes.back()->exited = true;
        supervisor_.tick();
    }

    common::FakeClock clock_;
    common::FakeLogger logger_;
    cp::FakeMessageChannel link_;
    FakeVideoProcessLauncher launcher_;
    std::vector<VideoProcessState> states_;
    int failed_notices_ = 0;
    std::vector<std::pair<std::string, video::SourceStatusEvent>> source_events_;
    std::uint64_t seq_ = 0;
    std::optional<cp::VideoRecorderResult> target_error_;
    std::vector<video::VideoRecordingReport> recording_reports_;
    std::vector<video::VideoRecoveryReport> recovery_reports_;
    std::vector<video::VideoStreamReport> stream_reports_;
    VideoProcessSupervisor supervisor_;
};

TEST_F(VideoProcessSupervisorTest, StartsStoppedAndLaunchesOnDemand) {
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStopped);
    EXPECT_TRUE(launcher_.processes.empty());

    supervisor_.ensure_started();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStarting);
    ASSERT_EQ(launcher_.processes.size(), 1U);
    // 起動中にもう一度求められても、2 つ目は起動しない。
    supervisor_.ensure_started();
    EXPECT_EQ(launcher_.processes.size(), 1U);

    hello();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kRunning);
    EXPECT_EQ(states_, (std::vector{VideoProcessState::kStarting, VideoProcessState::kRunning}));
}

TEST_F(VideoProcessSupervisorTest, KeepsRunningWhileHeartbeatsArrive) {
    start_running();
    run_healthy_for(60s);
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kRunning);
    EXPECT_EQ(launcher_.processes.size(), 1U);
    EXPECT_FALSE(launcher_.processes[0]->terminated);
}

TEST_F(VideoProcessSupervisorTest, TerminatesHungProcessAfterHeartbeatTimeoutAndRestarts) {
    start_running();
    // heartbeat が途切れても、3 秒までは待つ。
    clock_.advance(video::kHeartbeatTimeout - 1ms);
    supervisor_.tick();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kRunning);
    EXPECT_FALSE(launcher_.processes[0]->terminated);

    clock_.advance(1ms);
    supervisor_.tick();
    EXPECT_TRUE(launcher_.processes[0]->terminated);
    ASSERT_EQ(launcher_.processes.size(), 2U);
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStarting);
    hello();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kRunning);
}

TEST_F(VideoProcessSupervisorTest, RestartsAfterCrash) {
    start_running();
    crash_current();
    ASSERT_EQ(launcher_.processes.size(), 2U);
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStarting);
    EXPECT_EQ(states_.back(), VideoProcessState::kStarting);
    EXPECT_EQ(failed_notices_, 0);
}

TEST_F(VideoProcessSupervisorTest, TerminatesProcessThatNeverSaysHello) {
    supervisor_.ensure_started();
    clock_.advance(kVideoStartTimeout - 1ms);
    supervisor_.tick();
    EXPECT_FALSE(launcher_.processes[0]->terminated);
    // 起動中の heartbeat は hello の代わりにならない。
    heartbeat();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStarting);

    clock_.advance(1ms);
    supervisor_.tick();
    EXPECT_TRUE(launcher_.processes[0]->terminated);
    EXPECT_EQ(launcher_.processes.size(), 2U);
}

TEST_F(VideoProcessSupervisorTest, FailsAfterMoreThanThreeRestartsWithinFiveMinutes) {
    start_running();
    for (std::size_t i = 0; i < kVideoMaxRestarts; ++i) {
        clock_.advance(10s);
        crash_current();
        hello();
        ASSERT_EQ(supervisor_.state(), VideoProcessState::kRunning);
    }
    EXPECT_EQ(launcher_.processes.size(), 1 + kVideoMaxRestarts);

    // 5 分のうちに 4 回目の停止。もう起動し直さない。
    clock_.advance(10s);
    crash_current();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kFailed);
    EXPECT_EQ(launcher_.processes.size(), 1 + kVideoMaxRestarts);
    EXPECT_EQ(failed_notices_, 1);
    EXPECT_EQ(states_.back(), VideoProcessState::kFailed);

    // FAILED の間は、コマンドでの起動の求めでも起動しない。
    supervisor_.ensure_started();
    clock_.advance(10min);
    supervisor_.tick();
    EXPECT_EQ(launcher_.processes.size(), 1 + kVideoMaxRestarts);
}

TEST_F(VideoProcessSupervisorTest, RestartsOlderThanFiveMinutesDoNotCount) {
    start_running();
    for (std::size_t i = 0; i < kVideoMaxRestarts; ++i) {
        crash_current();
        hello();
    }
    // 最初の再起動から 5 分たてば、その分は数えない。
    clock_.advance(kVideoRestartWindow);
    crash_current();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStarting);
    EXPECT_EQ(launcher_.processes.size(), 2 + kVideoMaxRestarts);
    EXPECT_EQ(failed_notices_, 0);
}

TEST_F(VideoProcessSupervisorTest, OperatorRestartLeavesFailedState) {
    start_running();
    for (std::size_t i = 0; i <= kVideoMaxRestarts; ++i) {
        crash_current();
        if (supervisor_.state() == VideoProcessState::kStarting) {
            hello();
        }
    }
    ASSERT_EQ(supervisor_.state(), VideoProcessState::kFailed);
    const auto launched = launcher_.processes.size();

    supervisor_.restart();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStarting);
    EXPECT_EQ(launcher_.processes.size(), launched + 1);
    hello();
    // 回数を数え直したので、また自動で起動し直す。
    crash_current();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStarting);
}

TEST_F(VideoProcessSupervisorTest, OperatorRestartIgnoredWhileRunning) {
    start_running();
    supervisor_.restart();
    EXPECT_EQ(launcher_.processes.size(), 1U);
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kRunning);
}

TEST_F(VideoProcessSupervisorTest, LaunchFailuresCountTowardTheLimit) {
    launcher_.fail_with = VideoLaunchError::kExecutableMissing;
    supervisor_.ensure_started();
    // 起動に失敗し続けても、上限で止まり、起動を繰り返し続けない。
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kFailed);
    EXPECT_EQ(failed_notices_, 1);
    EXPECT_TRUE(launcher_.processes.empty());
}

TEST_F(VideoProcessSupervisorTest, MismatchedProtocolVersionIsAFailure) {
    supervisor_.ensure_started();
    hello(video::kLinkProtocolVersion + 1);
    EXPECT_TRUE(launcher_.processes[0]->terminated);
    EXPECT_EQ(launcher_.processes.size(), 2U);
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStarting);
}

TEST_F(VideoProcessSupervisorTest, IgnoresMalformedMessages) {
    start_running();
    supervisor_.on_link_message("not json");
    supervisor_.on_link_message(R"({"type":"heartbeat","seq":-1})");
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kRunning);
    // 不正なメッセージは heartbeat として数えない。
    clock_.advance(video::kHeartbeatTimeout);
    supervisor_.on_link_message("not json");
    supervisor_.tick();
    EXPECT_TRUE(launcher_.processes[0]->terminated);
}

TEST_F(VideoProcessSupervisorTest, StopAsksProcessToExitThenReportsStopped) {
    start_running();
    supervisor_.stop();
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStopped);
    ASSERT_EQ(link_.sent().size(), 1U);
    EXPECT_EQ(link_.sent()[0], video::encode_engine_to_video(video::VideoShutdown{}));
    EXPECT_EQ(launcher_.processes[0]->waits, 1);
    EXPECT_FALSE(launcher_.processes[0]->terminated);
    EXPECT_EQ(states_.back(), VideoProcessState::kStopped);
    // 止めた後に届いた送り残しは無視する。
    heartbeat();
    supervisor_.tick();
    EXPECT_EQ(launcher_.processes.size(), 1U);
}

TEST_F(VideoProcessSupervisorTest, StopTerminatesProcessThatDoesNotExit) {
    start_running();
    launcher_.processes[0]->exits_on_wait = false;
    supervisor_.stop();
    EXPECT_TRUE(launcher_.processes[0]->terminated);
    EXPECT_EQ(supervisor_.state(), VideoProcessState::kStopped);
}

// 送ったメッセージのうち、pa-video への T だけを順に取り出す。
template <typename T>
std::vector<T> sent_of(const cp::FakeMessageChannel& link) {
    std::vector<T> out;
    for (const auto& text : link.sent()) {
        const auto decoded = video::decode_engine_to_video(text);
        if (decoded) {
            if (const auto* m = std::get_if<T>(&decoded.value())) {
                out.push_back(*m);
            }
        }
    }
    return out;
}

video::VideoProgramState program_with_source(const std::string& id) {
    video::VideoProgramState state;
    video::VideoSource source;
    source.id = id;
    source.kind = video::VideoSourceKind::kDisplay;
    source.display_device = "DISPLAY1";
    state.sources.push_back(source);
    return state;
}

TEST_F(VideoProcessSupervisorTest, SendsRememberedStateWhenVideoProcessConnects) {
    // 止まっている間に伝えられた状態は、接続したときに送る。
    supervisor_.update_state(program_with_source("src-a"));
    supervisor_.set_preview_enabled(true);
    EXPECT_TRUE(sent_of<video::VideoStateUpdate>(link_).empty());
    start_running();
    ASSERT_EQ(sent_of<video::VideoStateUpdate>(link_).size(), 1U);
    EXPECT_EQ(sent_of<video::VideoStateUpdate>(link_)[0].state, program_with_source("src-a"));
    EXPECT_EQ(sent_of<video::VideoPreviewRequest>(link_),
              (std::vector{video::VideoPreviewRequest{true}}));

    // 動いている間の変化はすぐに送る。
    supervisor_.update_state(program_with_source("src-b"));
    EXPECT_EQ(sent_of<video::VideoStateUpdate>(link_).back().state, program_with_source("src-b"));

    // 起動し直した pa-video にも、最新の状態を送り直す。
    crash_current();
    hello();
    EXPECT_EQ(sent_of<video::VideoStateUpdate>(link_).size(), 3U);
    EXPECT_EQ(sent_of<video::VideoStateUpdate>(link_).back().state, program_with_source("src-b"));
    EXPECT_EQ(sent_of<video::VideoPreviewRequest>(link_).size(), 2U);
}

TEST_F(VideoProcessSupervisorTest, PassesSourceReportsToListenerOnlyWhileRunning) {
    supervisor_.ensure_started();
    // 接続の前の知らせは捨てる。
    supervisor_.on_link_message(video::encode_video_to_engine(
        video::VideoSourceReport{"src-a", video::SourceStatusEvent::kAcquired}));
    EXPECT_TRUE(source_events_.empty());
    hello();
    supervisor_.on_link_message(video::encode_video_to_engine(
        video::VideoSourceReport{"src-a", video::SourceStatusEvent::kLost}));
    ASSERT_EQ(source_events_.size(), 1U);
    EXPECT_EQ(source_events_[0], (std::pair<std::string, video::SourceStatusEvent>{
                                     "src-a", video::SourceStatusEvent::kLost}));
}

TEST_F(VideoProcessSupervisorTest, KeepsOnlyTheLatestPreviewWhileSubscribed) {
    start_running();
    const std::vector<std::uint8_t> first{1, 2, 3};
    const std::vector<std::uint8_t> second{4, 5, 6};
    // 購読していなければ捨てる。
    supervisor_.on_link_message(video::encode_video_to_engine(video::make_preview_frame(first)));
    EXPECT_FALSE(supervisor_.take_preview());

    supervisor_.set_preview_enabled(true);
    EXPECT_EQ(sent_of<video::VideoPreviewRequest>(link_),
              (std::vector{video::VideoPreviewRequest{true}}));
    supervisor_.on_link_message(video::encode_video_to_engine(video::make_preview_frame(first)));
    supervisor_.on_link_message(video::encode_video_to_engine(video::make_preview_frame(second)));
    EXPECT_EQ(supervisor_.take_preview(), video::make_preview_frame(second).jpeg_base64);
    EXPECT_FALSE(supervisor_.take_preview());

    // 購読をやめたら、残りも捨てる。
    supervisor_.on_link_message(video::encode_video_to_engine(video::make_preview_frame(first)));
    supervisor_.set_preview_enabled(false);
    EXPECT_FALSE(supervisor_.take_preview());
    EXPECT_EQ(sent_of<video::VideoPreviewRequest>(link_).back(), video::VideoPreviewRequest{false});
}

TEST_F(VideoProcessSupervisorTest, StartRecordingWhileRunningSendsStartAtOnce) {
    start_running();
    const auto target = supervisor_.start_recording("/media");
    ASSERT_TRUE(target);
    EXPECT_EQ(target.value().take, "20261212-101500");
    EXPECT_EQ(sent_of<video::VideoRecordingStart>(link_),
              std::vector<video::VideoRecordingStart>{{"/media/20261212-101500/01-Program.mp4"}});

    supervisor_.stop_recording();
    EXPECT_EQ(sent_of<video::VideoRecordingStop>(link_).size(), 1U);
}

TEST_F(VideoProcessSupervisorTest, StartRecordingWhileStartingWaitsForHelloAfterState) {
    supervisor_.ensure_started();
    supervisor_.update_state(program_with_source("src-a"));
    ASSERT_TRUE(supervisor_.start_recording("/media"));
    // 接続の前には送らない（pa-video はまだ受け取れない）。
    EXPECT_TRUE(link_.sent().empty());

    hello();
    const auto sent = link_.sent();
    ASSERT_EQ(sent.size(), 2U);
    // 番組の状態（キャンバス）を先に、録画の開始を後に送る。
    EXPECT_TRUE(std::holds_alternative<video::VideoStateUpdate>(
        video::decode_engine_to_video(sent[0]).value()));
    EXPECT_TRUE(std::holds_alternative<video::VideoRecordingStart>(
        video::decode_engine_to_video(sent[1]).value()));

    // 一度送った開始は、起動し直しても送り直さない（session が失敗として扱う）。
    crash_current();
    hello();
    EXPECT_EQ(sent_of<video::VideoRecordingStart>(link_).size(), 1U);
}

TEST_F(VideoProcessSupervisorTest, StopBeforeHelloCancelsPendingStart) {
    supervisor_.ensure_started();
    ASSERT_TRUE(supervisor_.start_recording("/media"));
    supervisor_.stop_recording();
    hello();
    EXPECT_TRUE(sent_of<video::VideoRecordingStart>(link_).empty());
    EXPECT_TRUE(sent_of<video::VideoRecordingStop>(link_).empty());
}

TEST_F(VideoProcessSupervisorTest, StartRecordingFailsWhenTakeFolderCannotBeMade) {
    start_running();
    target_error_ = cp::VideoRecorderResult::kFolderUnavailable;
    const auto target = supervisor_.start_recording("/media");
    ASSERT_FALSE(target);
    EXPECT_EQ(target.error(), cp::VideoRecorderResult::kFolderUnavailable);
    EXPECT_TRUE(sent_of<video::VideoRecordingStart>(link_).empty());
}

TEST_F(VideoProcessSupervisorTest, WithoutTargetFactoryRecordingIsFolderUnavailable) {
    VideoProcessSupervisor bare(VideoProcessSupervisor::Ports{launcher_, link_, clock_, logger_},
                                VideoProcessSupervisor::Listener{});
    const auto target = bare.start_recording("/media");
    ASSERT_FALSE(target);
    EXPECT_EQ(target.error(), cp::VideoRecorderResult::kFolderUnavailable);
}

TEST_F(VideoProcessSupervisorTest, RecoveryRequestsWaitForConnection) {
    supervisor_.ensure_started();
    supervisor_.recover_recording("/media/a/01-Program.mp4");
    supervisor_.recover_recording("/media/b/01-Program.mp4");
    EXPECT_TRUE(link_.sent().empty());
    hello();
    EXPECT_EQ(sent_of<video::VideoRecoveryRequest>(link_),
              (std::vector<video::VideoRecoveryRequest>{{"/media/a/01-Program.mp4"},
                                                        {"/media/b/01-Program.mp4"}}));
    // 動いている間の求めはすぐに送る。
    supervisor_.recover_recording("/media/c/01-Program.mp4");
    EXPECT_EQ(sent_of<video::VideoRecoveryRequest>(link_).size(), 3U);
}

TEST_F(VideoProcessSupervisorTest, PendingStartIsDroppedWhenProcessFails) {
    supervisor_.ensure_started();
    ASSERT_TRUE(supervisor_.start_recording("/media"));
    for (std::size_t i = 0; i <= kVideoMaxRestarts; ++i) {
        crash_current();
    }
    ASSERT_EQ(supervisor_.state(), VideoProcessState::kFailed);
    supervisor_.restart();
    hello();
    EXPECT_TRUE(sent_of<video::VideoRecordingStart>(link_).empty());
}

TEST_F(VideoProcessSupervisorTest, PassesRecordingAndRecoveryReportsToListener) {
    // 接続の前の知らせは捨てる。
    supervisor_.ensure_started();
    supervisor_.on_link_message(video::encode_video_to_engine(
        video::VideoRecordingReport{"/m/t/01-Program.mp4", video::RecordingEvent::kStarted, {}}));
    EXPECT_TRUE(recording_reports_.empty());

    hello();
    const video::VideoRecordingReport failed{"/m/t/01-Program.mp4", video::RecordingEvent::kFailed,
                                             video::RecordingFailure::kDiskFull};
    supervisor_.on_link_message(video::encode_video_to_engine(failed));
    const video::VideoRecoveryReport recovered{"/m/u/01-Program.mp4",
                                               video::RecoveryOutcome::kTruncated};
    supervisor_.on_link_message(video::encode_video_to_engine(recovered));
    EXPECT_EQ(recording_reports_, std::vector<video::VideoRecordingReport>{failed});
    EXPECT_EQ(recovery_reports_, std::vector<video::VideoRecoveryReport>{recovered});
}

video::StreamTarget stream_target() {
    video::StreamTarget target;
    target.host = "obs.example";
    target.port = 9000;
    target.passphrase = "correct horse battery";
    return target;
}

TEST_F(VideoProcessSupervisorTest, StreamRequestsAreSentWhileRunningAndReportsForwarded) {
    start_running();
    supervisor_.start_stream(stream_target());
    supervisor_.test_stream(stream_target());
    supervisor_.stop_stream();
    EXPECT_EQ(sent_of<video::VideoStreamStart>(link_),
              std::vector<video::VideoStreamStart>{{stream_target()}});
    EXPECT_EQ(sent_of<video::VideoStreamTest>(link_).size(), 1U);
    EXPECT_EQ(sent_of<video::VideoStreamStop>(link_).size(), 1U);
    supervisor_.on_link_message(video::encode_video_to_engine(
        video::VideoStreamReport{video::StreamEvent::kFailed, video::StreamFailure::kRejected}));
    ASSERT_EQ(stream_reports_.size(), 1U);
    EXPECT_EQ(stream_reports_[0].failure, video::StreamFailure::kRejected);
    // 宛先の passphrase はログに出さない。
    for (const auto& entry : logger_.entries()) {
        EXPECT_EQ(entry.message.find("correct horse"), std::string::npos) << entry.message;
    }
}

TEST_F(VideoProcessSupervisorTest, StreamRequestsWhileStartingAreSentInOrderAfterState) {
    supervisor_.ensure_started();
    supervisor_.update_state(program_with_source("src-a"));
    // 何も始めていなければ、止める求めは覚えない。
    supervisor_.stop_stream();
    supervisor_.start_stream(stream_target());
    supervisor_.stop_stream();
    supervisor_.test_stream(stream_target());
    EXPECT_TRUE(link_.sent().empty());

    hello();
    const auto sent = link_.sent();
    ASSERT_EQ(sent.size(), 4U);
    // 番組の状態（キャンバス）を先に、外部出力の求めを受けた順に送る。開始を止めで取り消さない
    // （pa-video は開始ごとに終わりの知らせを返し、session はそれを数える）。
    const auto at = [&](std::size_t i) { return video::decode_engine_to_video(sent[i]).value(); };
    EXPECT_TRUE(std::holds_alternative<video::VideoStateUpdate>(at(0)));
    EXPECT_TRUE(std::holds_alternative<video::VideoStreamStart>(at(1)));
    EXPECT_TRUE(std::holds_alternative<video::VideoStreamStop>(at(2)));
    EXPECT_TRUE(std::holds_alternative<video::VideoStreamTest>(at(3)));
}

TEST_F(VideoProcessSupervisorTest, PendingStreamRequestsAreDroppedWhenProcessFails) {
    supervisor_.ensure_started();
    supervisor_.start_stream(stream_target());
    for (std::size_t i = 0; i <= kVideoMaxRestarts; ++i) {
        crash_current();
    }
    ASSERT_EQ(supervisor_.state(), VideoProcessState::kFailed);
    supervisor_.restart();
    hello();
    EXPECT_TRUE(sent_of<video::VideoStreamStart>(link_).empty());
}

}  // namespace
}  // namespace vocroz::engine
