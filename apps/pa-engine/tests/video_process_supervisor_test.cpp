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
        : supervisor_(VideoProcessSupervisor::Ports{launcher_, link_, clock_, logger_},
                      VideoProcessSupervisor::Listener{
                          [this](VideoProcessState state) { states_.push_back(state); },
                          [this] { ++failed_notices_; }}) {}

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
    std::uint64_t seq_ = 0;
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

}  // namespace
}  // namespace vocroz::engine
