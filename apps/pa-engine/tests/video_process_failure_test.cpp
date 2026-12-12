// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のプロセス（pa-video）がハングしても、異常終了しても、音声が止まらないことの結合テスト
// （docs/adr/0046-video-architecture.md）。
//
// 本物の Mixer と EngineMixer を別のスレッド（オーディオスレッドの代わり）で回し続け、
// VideoProcessSupervisor が起動の直前に録画と外部出力の音声のストリームタップ（AudioFeedWriter）を
// つなぐ。pa-video の代わりは、共有メモリの代わりのメモリを読むスレッドと、heartbeat を送る
// テストの手順で表す。その上で
// - pa-video がハングした（リングを読まず、heartbeat も送らない）
// - pa-video が異常終了した
// のそれぞれで、オーディオスレッドが待たずに音を出し続け、Supervisor がプロセスを終わらせて
// 起動し直し、起動し直した pa-video がまた音声を受け取れることを確かめる。
// 実際のプロセスとパイプを使う同じ場面は、Windows の CI で video_process_test.cpp が確かめる。

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/audio_core/mixer.h"
#include "vocroz/session/entity_ids.h"
#include "vocroz/video/audio_feed_reader.h"
#include "vocroz/video/audio_feed_ring.h"
#include "vocroz/video/audio_feed_writer.h"
#include "vocroz/video/link_codec.h"

#include "engine_constants.h"
#include "engine_mixer.h"
#include "fakes/fake_audio_source.h"
#include "fakes/fake_clock.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_message_channel.h"
#include "fakes/fake_performance_counter.h"
#include "video_process_supervisor.h"

namespace vocroz::engine {
namespace {

namespace ac = audio_core;
namespace cp = control_protocol;
using namespace std::chrono_literals;

// オーディオスレッドの 1 回のコールバックの長さ（48 kHz で約 2.7 ms）。
constexpr std::size_t kCallbackFrames = 128;
// 1 回休むまでに回すコールバックの数。Windows の sleep_for(1ms) はタイマーの分解能で 15 ms ほど
// 休むことがあるので、休む間隔によらず実時間より速く回し、リング（2 秒分）があふれる場面を
// 短い時間で起こせるようにする。
constexpr std::uint64_t kCallbacksPerWake = 16;
// コールバック 1 回の処理の上限の目安。実際は数十 µs で終わる。CI のスレッドの割り込みで誤って
// 失敗しないよう、デバイスの周期と同じ桁で緩く取る。待つ処理が混じれば秒の単位になる。
constexpr auto kMaxCallbackDuration = 50ms;
// 待つ上限。CI の遅いマシンでも越えない長さにする。
constexpr auto kWaitLimit = 10s;

// 共有メモリの代わりの、キャッシュラインの境界から始まるメモリ。
struct SharedMemoryStandIn {
    static constexpr std::size_t kAlignment = 64;
    struct Deleter {
        void operator()(std::byte* p) const noexcept {
            ::operator delete[](p, std::align_val_t{kAlignment});
        }
    };
    explicit SharedMemoryStandIn(std::size_t bytes)
        : size(bytes),
          data(static_cast<std::byte*>(::operator new[](bytes, std::align_val_t{kAlignment}))) {}
    std::span<std::byte> span() {
        return {data.get(), size};
    }
    std::size_t size;
    std::unique_ptr<std::byte[], Deleter> data;
};

// オーディオスレッドの代わり。止めるまでミキサーを回し、出した音と処理時間を記録する。
class AudioThread {
public:
    explicit AudioThread(ac::Mixer& mixer)
        : thread_([this, &mixer] {
              std::vector<float> out(kCallbackFrames * 2);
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
                  if (callbacks_.fetch_add(1) % kCallbacksPerWake == 0) {
                      std::this_thread::sleep_for(1ms);
                  }
              }
          }) {}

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
    std::atomic<std::uint64_t> callbacks_{0};
    std::atomic<std::uint64_t> audible_callbacks_{0};
    std::atomic<std::int64_t> longest_ns_{0};
    std::thread thread_;
};

// pa-video の代わりのプロセス。テストがハングと異常終了を起こす。
struct StandInProcess {
    std::atomic<bool> exited{false};
    std::atomic<bool> terminated{false};
};

class StandInVideoProcess final : public VideoProcess {
public:
    explicit StandInVideoProcess(std::shared_ptr<StandInProcess> state)
        : state_(std::move(state)) {}
    bool has_exited() override {
        return state_->exited.load();
    }
    bool wait_for_exit(std::chrono::milliseconds /*timeout*/) override {
        state_->exited.store(true);
        return true;
    }
    void terminate() override {
        state_->terminated.store(true);
        state_->exited.store(true);
    }

private:
    std::shared_ptr<StandInProcess> state_;
};

class StandInLauncher final : public VideoProcessLauncher {
public:
    common::Result<std::unique_ptr<VideoProcess>, VideoLaunchError> launch() override {
        processes.push_back(std::make_shared<StandInProcess>());
        return std::unique_ptr<VideoProcess>{
            std::make_unique<StandInVideoProcess>(processes.back())};
    }
    std::vector<std::shared_ptr<StandInProcess>> processes;
};

// pa-video の中のリングの読み手（エンコードスレッドの代わり）。
class FeedReaderThread {
public:
    explicit FeedReaderThread(video::AudioFeedRing ring)
        : reader_(ring), thread_([this] {
              std::vector<float> left(video::kAudioFeedFramesPerSlot);
              std::vector<float> right(video::kAudioFeedFramesPerSlot);
              while (!stop_.load()) {
                  while (const auto block = reader_.read(left, right)) {
                      received_.fetch_add(1);
                      if (left[0] != 0.0F) {
                          audible_.fetch_add(1);
                      }
                  }
                  // pa-video は 5 ms ごとに読みに来る。
                  std::this_thread::sleep_for(5ms);
              }
          }) {}
    ~FeedReaderThread() {
        stop_.store(true);
        thread_.join();
    }
    [[nodiscard]] std::uint64_t audible() const {
        return audible_.load();
    }

private:
    video::AudioFeedReader reader_;
    std::atomic<bool> stop_{false};
    std::atomic<std::uint64_t> received_{0};
    std::atomic<std::uint64_t> audible_{0};
    std::thread thread_;
};

template <typename Predicate>
bool wait_until(Predicate predicate) {
    const auto deadline = std::chrono::steady_clock::now() + kWaitLimit;
    while (!predicate()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

class VideoProcessFailureTest : public ::testing::Test {
protected:
    VideoProcessFailureTest()
        : mixer_(ac::MixerConfig{kMixerFaderCapacity, kMixerMeterCapacity}, clock_, counter_),
          engine_(mixer_, logger_),
          ring_(video::AudioFeedRing::create(memory_.span()).value()),
          supervisor_(
              VideoProcessSupervisor::Ports{launcher_, link_, clock_, logger_},
              VideoProcessSupervisor::Listener{
                  [this](cp::VideoProcessState state) {
                      // composition_root.cpp と同じく、起動の直前にタップをつなぐ。
                      if (state == cp::VideoProcessState::kStarting && !engine_.has_video_feed()) {
                          ASSERT_TRUE(engine_.attach_video_feed(
                              session::kMasterEntityId,
                              std::make_shared<video::AudioFeedWriter>(ring_, nullptr)));
                      }
                  },
                  {}}) {
        // 子機の音がストリップと Master を通って鳴っている本番の状態にする。
        engine_.add_channel("ch-1");
        EXPECT_TRUE(engine_.attach_source(
            "ch-1", std::make_shared<ac::FakeAudioSource>(ac::FakeAudioSource::constant(0.25F))));
        engine_.set_channel_muted("ch-1", false);
        engine_.set_master_muted(false);
    }

    // pa-video の代わりが接続し、リングを読み始める。
    void connect_video() {
        supervisor_.on_link_message(video::encode_video_to_engine(video::VideoHello{}));
        ASSERT_EQ(supervisor_.state(), cp::VideoProcessState::kRunning);
        reader_.emplace(video::AudioFeedRing::attach(memory_.span()).value());
    }

    // 実時間で少し待つ間、コントロールスレッドの周期処理を回す。
    void run_control_for(std::chrono::milliseconds duration) {
        const auto until = std::chrono::steady_clock::now() + duration;
        while (std::chrono::steady_clock::now() < until) {
            engine_.collect();
            supervisor_.tick();
            std::this_thread::sleep_for(5ms);
        }
    }

    common::FakeClock clock_;
    ac::FakePerformanceCounter counter_;
    common::FakeLogger logger_;
    cp::FakeMessageChannel link_;
    StandInLauncher launcher_;
    ac::Mixer mixer_;
    EngineMixer engine_;
    SharedMemoryStandIn memory_{video::AudioFeedRing::required_bytes()};
    video::AudioFeedRing ring_;
    VideoProcessSupervisor supervisor_;
    std::optional<FeedReaderThread> reader_;
};

TEST_F(VideoProcessFailureTest, AudioKeepsPlayingWhenVideoProcessHangsOrCrashes) {
    AudioThread audio(mixer_);
    ASSERT_TRUE(wait_until([&] { return audio.audible_callbacks() > 0; }));

    // 起動して接続し、録画用の音声を受け取る。
    supervisor_.ensure_started();
    connect_video();
    ASSERT_TRUE(wait_until([&] { return reader_->audible() > 0; }));

    // --- ハング: リングを読まず、heartbeat も送らない ---
    reader_.reset();
    const auto dropped_before = ring_.dropped_blocks();
    const auto audible_before_hang = audio.audible_callbacks();
    // リング（2 秒分）があふれるまで回す。オーディオスレッドは待たずに捨てる。
    ASSERT_TRUE(wait_until([&] {
        engine_.collect();
        return ring_.dropped_blocks() > dropped_before;
    }));
    clock_.advance(video::kHeartbeatTimeout);
    run_control_for(20ms);
    ASSERT_EQ(launcher_.processes.size(), 2U);
    EXPECT_TRUE(launcher_.processes[0]->terminated.load());
    EXPECT_GT(audio.audible_callbacks(), audible_before_hang);

    // 起動し直した pa-video は、また音声を受け取れる。
    connect_video();
    ASSERT_TRUE(wait_until([&] { return reader_->audible() > 0; }));

    // --- 異常終了 ---
    reader_.reset();
    launcher_.processes[1]->exited.store(true);
    const auto audible_before_crash = audio.audible_callbacks();
    run_control_for(20ms);
    ASSERT_EQ(launcher_.processes.size(), 3U);
    EXPECT_EQ(supervisor_.state(), cp::VideoProcessState::kStarting);
    ASSERT_TRUE(wait_until([&] { return audio.audible_callbacks() > audible_before_crash + 10; }));
    connect_video();
    ASSERT_TRUE(wait_until([&] { return reader_->audible() > 0; }));

    // どの場面でも、オーディオスレッドのコールバックは待たされていない。
    EXPECT_LT(audio.longest(), kMaxCallbackDuration);
    reader_.reset();
}

}  // namespace
}  // namespace vocroz::engine
