// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のプロセス（pa-video）を実際に起動し、落としても固めても音声が止まらないことの結合テスト
// （Windows だけ。docs/adr/0046-video-architecture.md）。
//
// 本番と同じ部品（Win32VideoProcessLauncher、名前付きパイプ、名前のない共有メモリ、
// VideoProcessSupervisor）で本物の pa-video.exe を起動し、本物の Mixer と EngineMixer を別の
// スレッド（オーディオスレッドの代わり）で回し続ける。その上で
// - pa-video を外から強制終了する（異常終了）
// - pa-video のスレッドをすべて止める（ハング）
// のそれぞれで、オーディオスレッドが待たずに音を出し続け、Supervisor が起動し直し、起動し直した
// pa-video がまた共有メモリの音声を読むことを確かめる。
// 時刻はフェイクの時計で進め、heartbeat の途切れを実時間で 3 秒待たずに起こす。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <windows.h>

// tlhelp32.h は windows.h の型を使うので、並べ替えられないよう別のブロックに置く。
#include <tlhelp32.h>

#include "vocroz/audio_core/mixer.h"
#include "vocroz/control_protocol/ports/message_listener.h"
#include "vocroz/ipc/factories.h"
#include "vocroz/session/entity_ids.h"
#include "vocroz/video/audio_feed_ring.h"
#include "vocroz/video/audio_feed_writer.h"
#include "vocroz/video/link_messages.h"

#include "engine_constants.h"
#include "engine_mixer.h"
#include "fakes/fake_audio_source.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_logger.h"
#include "video_process_supervisor.h"
#include "win/qpc_performance_counter.h"
#include "win/win32_shared_memory.h"
#include "win/win32_video_process_launcher.h"

namespace vocroz::engine {
namespace {

namespace ac = audio_core;
namespace cp = control_protocol;
using namespace std::chrono_literals;

constexpr std::size_t kCallbackFrames = 128;
// 1 回休むまでに回すコールバックの数。Windows の sleep_for(1ms) はタイマーの分解能で 15 ms ほど
// 休むことがあるので、休む間隔によらず実時間より速く回し、リング（2 秒分）があふれる場面を
// 短い時間で起こせるようにする。
constexpr std::uint64_t kCallbacksPerWake = 16;
// コールバック 1 回の処理の上限の目安。実際は数十 µs で終わる。待つ処理が混じれば秒の単位になる。
constexpr auto kMaxCallbackDuration = 50ms;
// プロセスの起動と接続を待つ上限。CI の Windows のランナーでも間に合う長さにする。
constexpr auto kWaitLimit = 20s;
// pa-video が共有メモリを読んでいることを確かめる時間。リング（2 秒分）があふれるより長くする。
// オーディオスレッドの代わりは実時間より速く回すので、読まなければこの間に必ずあふれる。
constexpr auto kReadCheckDuration = 2500ms;

// オーディオスレッドの代わり。止めるまでミキサーを回し、出した音と処理時間を記録する。
class AudioThread {
public:
    explicit AudioThread(ac::Mixer& mixer)
        : thread_([this, &mixer] {
              std::vector<float> out(kCallbackFrames * 2);
              std::uint64_t callbacks = 0;
              while (!stop_.load()) {
                  const auto started = std::chrono::steady_clock::now();
                  mixer.render(ac::InterleavedBuffer{out, 2});
                  const auto took = std::chrono::steady_clock::now() - started;
                  longest_ns_.store(std::max<std::int64_t>(
                      longest_ns_.load(),
                      std::chrono::duration_cast<std::chrono::nanoseconds>(took).count()));
                  if (out[out.size() - 2] != 0.0F) {
                      audible_callbacks_.fetch_add(1);
                  }
                  if (++callbacks % kCallbacksPerWake == 0) {
                      std::this_thread::sleep_for(1ms);
                  }
              }
          }) {}
    AudioThread(const AudioThread&) = delete;
    AudioThread& operator=(const AudioThread&) = delete;
    ~AudioThread() {
        stop_.store(true);
        thread_.join();
    }

    [[nodiscard]] std::uint64_t audible_callbacks() const {
        return audible_callbacks_.load();
    }
    [[nodiscard]] std::chrono::nanoseconds longest() const {
        return std::chrono::nanoseconds{longest_ns_.load()};
    }

private:
    std::atomic<bool> stop_{false};
    std::atomic<std::uint64_t> audible_callbacks_{0};
    std::atomic<std::int64_t> longest_ns_{0};
    std::thread thread_;
};

// パイプの受信スレッドで受けたメッセージを、テストのスレッド（コントロールスレッドの代わり）へ渡す。
class LinkInbox final : public cp::MessageListener {
public:
    void on_message(std::string_view message) override {
        const std::lock_guard lock{mutex_};
        messages_.emplace_back(message);
    }
    void on_closed() override {}

    [[nodiscard]] std::deque<std::string> take() {
        const std::lock_guard lock{mutex_};
        return std::exchange(messages_, {});
    }

private:
    std::mutex mutex_;
    std::deque<std::string> messages_;
};

// このテストが起動した pa-video.exe のプロセス ID。動いているものだけを返す。
std::vector<DWORD> running_video_processes() {
    std::vector<DWORD> found;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return found;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more != FALSE;
         more = Process32NextW(snapshot, &entry)) {
        if (entry.th32ParentProcessID == GetCurrentProcessId() &&
            _wcsicmp(entry.szExeFile, L"pa-video.exe") == 0) {
            found.push_back(entry.th32ProcessID);
        }
    }
    CloseHandle(snapshot);
    return found;
}

// 異常終了の代わりに、外から強制終了する。
bool kill_process(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
    if (process == nullptr) {
        return false;
    }
    const bool killed = TerminateProcess(process, 0xDEAD) != FALSE &&
                        WaitForSingleObject(process, 10000) == WAIT_OBJECT_0;
    CloseHandle(process);
    return killed;
}

// ハングの代わりに、プロセスのスレッドをすべて止める。
bool suspend_process(DWORD pid) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return false;
    }
    bool suspended = false;
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Thread32First(snapshot, &entry); more != FALSE;
         more = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != pid) {
            continue;
        }
        HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID);
        if (thread != nullptr) {
            suspended = SuspendThread(thread) != static_cast<DWORD>(-1) || suspended;
            CloseHandle(thread);
        }
    }
    CloseHandle(snapshot);
    return suspended;
}

class VideoProcessTest : public ::testing::Test {
protected:
    VideoProcessTest()
        : data_dir_(std::filesystem::temp_directory_path() /
                    (L"vocroz-video-process-" + std::to_wstring(GetCurrentProcessId()))),
          mixer_(ac::MixerConfig{kMixerFaderCapacity, kMixerMeterCapacity}, clock_, counter_),
          engine_(mixer_, logger_) {
        std::filesystem::create_directories(data_dir_);
        engine_.add_channel("ch-1");
        EXPECT_TRUE(engine_.attach_source(
            "ch-1", std::make_shared<ac::FakeAudioSource>(ac::FakeAudioSource::constant(0.25F))));
        engine_.set_channel_muted("ch-1", false);
        engine_.set_master_muted(false);
    }
    ~VideoProcessTest() override {
        if (supervisor_) {
            supervisor_->stop();
        }
        supervisor_.reset();
        launcher_.reset();
        if (link_) {
            link_->set_listener(nullptr);
        }
        link_.reset();
        std::error_code ignored;
        std::filesystem::remove_all(data_dir_, ignored);
    }

    // composition_root.cpp と同じ手順で、パイプ、共有メモリ、起動と監視を用意する。
    void SetUp() override {
        const auto pipe_name = ipc::video_pipe_name(data_dir_);
        ASSERT_TRUE(pipe_name.has_value());
        auto link = ipc::make_pipe_server(pipe_name.value(), logger_);
        ASSERT_TRUE(link.has_value());
        link_ = std::move(link).value();
        link_->set_listener(&inbox_);
        memory_ = win::Win32SharedMemory::create(video::AudioFeedRing::required_bytes());
        ASSERT_NE(memory_, nullptr);
        const auto ring = video::AudioFeedRing::create(memory_->memory());
        ASSERT_TRUE(ring.has_value());
        ring_ = ring.value();
        launcher_ = std::make_unique<win::Win32VideoProcessLauncher>(
            std::filesystem::path{VOCROZ_PA_VIDEO_EXE}, data_dir_, "info", memory_->handle(),
            logger_);
        supervisor_ = std::make_unique<VideoProcessSupervisor>(
            VideoProcessSupervisor::Ports{*launcher_, *link_, clock_, logger_},
            VideoProcessSupervisor::Listener{
                [this](cp::VideoProcessState state) {
                    if (state == cp::VideoProcessState::kStarting && !engine_.has_video_feed()) {
                        EXPECT_TRUE(engine_.attach_video_feed(
                            session::kMasterEntityId,
                            std::make_shared<video::AudioFeedWriter>(*ring_, memory_)));
                    }
                },
                {}});
    }

    // コントロールスレッドの周期処理を 1 回分回す。
    void pump() {
        for (const auto& message : inbox_.take()) {
            supervisor_->on_link_message(message);
        }
        engine_.collect();
        supervisor_->tick();
    }

    template <typename Predicate>
    bool pump_until(Predicate predicate) {
        const auto deadline = std::chrono::steady_clock::now() + kWaitLimit;
        while (!predicate()) {
            if (std::chrono::steady_clock::now() >= deadline) {
                return false;
            }
            pump();
            std::this_thread::sleep_for(5ms);
        }
        return true;
    }

    void pump_for(std::chrono::milliseconds duration) {
        const auto until = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < until) {
            pump();
            std::this_thread::sleep_for(5ms);
        }
    }

    // 動いている pa-video が 1 つだけになるのを待ち、そのプロセス ID を返す。
    std::optional<DWORD> single_video_process() {
        std::vector<DWORD> found;
        if (!pump_until([&] {
                found = running_video_processes();
                return found.size() == 1;
            })) {
            return std::nullopt;
        }
        return found.front();
    }

    // pa-video が接続して RUNNING になり、共有メモリの音声を読み続けていることを確かめる。
    void expect_running_and_reading() {
        ASSERT_TRUE(
            pump_until([&] { return supervisor_->state() == cp::VideoProcessState::kRunning; }));
        // 読み始める前にたまったぶんの取りこぼしは数えない。
        pump_for(100ms);
        const auto dropped = ring_->dropped_blocks();
        pump_for(kReadCheckDuration);
        EXPECT_EQ(ring_->dropped_blocks(), dropped);
        EXPECT_EQ(supervisor_->state(), cp::VideoProcessState::kRunning);
    }

    std::filesystem::path data_dir_;
    common::FakeClock clock_;
    win::QpcPerformanceCounter counter_;
    common::FakeLogger logger_;
    ac::Mixer mixer_;
    EngineMixer engine_;
    LinkInbox inbox_;
    std::unique_ptr<cp::MessageChannel> link_;
    std::shared_ptr<win::Win32SharedMemory> memory_;
    std::optional<video::AudioFeedRing> ring_;
    std::unique_ptr<win::Win32VideoProcessLauncher> launcher_;
    std::unique_ptr<VideoProcessSupervisor> supervisor_;
};

TEST_F(VideoProcessTest, AudioKeepsPlayingWhenRealVideoProcessCrashesOrHangs) {
    AudioThread audio(mixer_);
    ASSERT_TRUE(pump_until([&] { return audio.audible_callbacks() > 0; }));

    // 起動して接続し、共有メモリの音声を読む。
    supervisor_->ensure_started();
    expect_running_and_reading();
    const auto first = single_video_process();
    ASSERT_TRUE(first.has_value());

    // --- 異常終了 ---
    const auto audible_before_crash = audio.audible_callbacks();
    ASSERT_TRUE(kill_process(*first));
    expect_running_and_reading();
    EXPECT_GT(audio.audible_callbacks(), audible_before_crash);
    const auto second = single_video_process();
    ASSERT_TRUE(second.has_value());
    EXPECT_NE(*second, *first);

    // --- ハング: heartbeat が途切れたら、Supervisor が終わらせて起動し直す ---
    const auto audible_before_hang = audio.audible_callbacks();
    ASSERT_TRUE(suspend_process(*second));
    pump_for(200ms);  // 止める前に送られていた heartbeat を受け取りきる
    clock_.advance(video::kHeartbeatTimeout + 1ms);
    ASSERT_TRUE(
        pump_until([&] { return supervisor_->state() == cp::VideoProcessState::kStarting; }));
    expect_running_and_reading();
    EXPECT_GT(audio.audible_callbacks(), audible_before_hang);
    const auto third = single_video_process();
    ASSERT_TRUE(third.has_value());
    EXPECT_NE(*third, *second);

    // どの場面でも、オーディオスレッドのコールバックは待たされていない。
    EXPECT_LT(audio.longest(), kMaxCallbackDuration);

    // 終了を求めると、pa-video は自分で終わる。
    supervisor_->stop();
    EXPECT_EQ(supervisor_->state(), cp::VideoProcessState::kStopped);
    EXPECT_TRUE(pump_until([&] { return running_video_processes().empty(); }));
}

}  // namespace
}  // namespace vocroz::engine
