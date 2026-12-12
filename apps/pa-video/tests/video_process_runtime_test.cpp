// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video のコントロールスレッドの仕事（VideoProcessRuntime）の単体テスト。hello と heartbeat の
// 送り方、shutdown とパイプの切断で止まること、番組の状態とプレビューの購読をパイプラインへ反映し、
// ソースの取り込みの状態とプレビューを送ること、合成の部品を作り直すこと、録画の求めを録画に渡し、
// 録画の結果を送ること、外部出力の求めを外部出力に渡し、その結果を送ること、捨てたフレームの数を
// ログに出すことを確かめる
// （docs/adr/0046-video-architecture.md）。

#include "video_process_runtime.h"

#include <array>
#include <cstdint>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/video/audio_feed_reader.h"
#include "vocroz/video/audio_feed_ring.h"
#include "vocroz/video/link_codec.h"
#include "vocroz/video/video_recorder.h"
#include "vocroz/video/video_streamer.h"

#include "fakes/fake_clock.h"
#include "fakes/fake_compositor.h"
#include "fakes/fake_frame_handle.h"
#include "fakes/fake_frame_source_factory.h"
#include "fakes/fake_logger.h"
#include "fakes/fake_message_channel.h"
#include "fakes/fake_preview_encoder.h"
#include "fakes/fake_recording_encoder_factory.h"
#include "fakes/fake_recording_storage.h"
#include "fakes/fake_stream_publisher_factory.h"
#include "video_constants.h"

namespace vocroz::pa_video {
namespace {

using namespace std::chrono_literals;

// 共有メモリの代わりの、キャッシュラインの境界から始まるメモリ。
class FeedMemory {
public:
    FeedMemory()
        : data_(static_cast<std::byte*>(::operator new[](video::AudioFeedRing::required_bytes(),
                                                         std::align_val_t{kAlignment}))) {}
    std::span<std::byte> span() {
        return {data_.get(), video::AudioFeedRing::required_bytes()};
    }

private:
    static constexpr std::size_t kAlignment = 64;
    struct Deleter {
        void operator()(std::byte* p) const noexcept {
            ::operator delete[](p, std::align_val_t{kAlignment});
        }
    };
    std::unique_ptr<std::byte[], Deleter> data_;
};

// 作った部品を数え、作れない場面を起こせる RendererFactory。
class FakeRendererFactory final : public RendererFactory {
public:
    std::optional<video::VideoPipeline::Renderer> create_renderer() override {
        ++created;
        if (fail) {
            return std::nullopt;
        }
        compositor = std::make_shared<video::FakeCompositor>();
        preview = std::make_shared<video::FakePreviewEncoder>();
        return video::VideoPipeline::Renderer{compositor, preview};
    }

    bool fail = false;
    int created = 0;
    std::shared_ptr<video::FakeCompositor> compositor;
    std::shared_ptr<video::FakePreviewEncoder> preview;
};

constexpr std::int64_t kQpcFrequency = 10'000'000;

class VideoProcessRuntimeTest : public ::testing::Test {
protected:
    // エンコードスレッドと録画の書き出しスレッドの代わりに、1 周ずつ回す。
    void run_recorder_threads() {
        recorder_.encode_step(0);
        while (recorder_.write_step()) {
        }
        while (streamer_.send_step()) {
        }
    }

    // 送ったメッセージのうち T だけを順に取り出す。
    template <typename T>
    std::vector<T> sent_of() const {
        std::vector<T> out;
        for (const auto& message : link_.sent()) {
            const auto decoded = video::decode_video_to_engine(message);
            if (decoded) {
                if (const auto* m = std::get_if<T>(&decoded.value())) {
                    out.push_back(*m);
                }
            }
        }
        return out;
    }

    static video::VideoProgramState state_with_window() {
        video::VideoProgramState state;
        video::VideoSource source;
        source.id = "src-a";
        source.kind = video::VideoSourceKind::kWindow;
        source.window_executable = "app.exe";
        source.window_title = "App";
        state.sources.push_back(source);
        state.program = video::VideoScene{
            "scene-1", "", {video::VideoLayer{"layer-1", "src-a", video::LayerGeometry{}}}};
        return state;
    }

    std::size_t heartbeats_sent() const {
        std::size_t count = 0;
        for (const auto& message : link_.sent()) {
            const auto decoded = video::decode_video_to_engine(message);
            if (decoded && std::holds_alternative<video::VideoHeartbeat>(decoded.value())) {
                ++count;
            }
        }
        return count;
    }

    FeedMemory memory_;
    video::AudioFeedRing ring_ = video::AudioFeedRing::create(memory_.span()).value();
    video::AudioFeedReader reader_{video::AudioFeedRing::attach(memory_.span()).value()};
    common::FakeClock clock_;
    common::FakeLogger logger_;
    control_protocol::FakeMessageChannel link_;
    video::FakeFrameSourceFactory sources_;
    FakeRendererFactory renderers_;
    video::VideoPipeline pipeline_{sources_, video::VideoPipeline::Renderer{}, kQpcFrequency};
    video::FakeRecordingEncoderFactory encoders_;
    video::FakeRecordingStorage storage_;
    video::FakeStreamPublisherFactory publishers_;
    video::VideoStreamer streamer_{video::VideoStreamer::Ports{publishers_}};
    video::VideoRecorder recorder_{video::VideoRecorder::Ports{reader_, pipeline_.encoder_queue(),
                                                               encoders_, storage_, &streamer_},
                                   kQpcFrequency};
    VideoProcessRuntime runtime_{VideoProcessRuntime::Ports{link_, clock_, logger_, pipeline_,
                                                            renderers_, recorder_, streamer_}};
};

TEST_F(VideoProcessRuntimeTest, SaysHelloFirstThenSendsHeartbeatsEveryInterval) {
    runtime_.start();
    ASSERT_EQ(link_.sent().size(), 1U);
    const auto hello = video::decode_video_to_engine(link_.sent()[0]);
    ASSERT_TRUE(hello.has_value());
    EXPECT_EQ(std::get<video::VideoHello>(hello.value()).protocol_version,
              video::kLinkProtocolVersion);

    // 5 ms ごとの周期処理で、500 ms ごとに 1 回だけ送る。
    for (int i = 0; i < 400; ++i) {
        clock_.advance(5ms);
        runtime_.tick();
    }
    EXPECT_EQ(heartbeats_sent(), 4U);
    const auto last = video::decode_video_to_engine(link_.sent().back());
    EXPECT_EQ(std::get<video::VideoHeartbeat>(last.value()).sequence, 4U);
    EXPECT_FALSE(runtime_.stop_requested());
}

TEST_F(VideoProcessRuntimeTest, DoesNotBurstHeartbeatsAfterALongStall) {
    runtime_.start();
    clock_.advance(10s);
    runtime_.tick();
    runtime_.tick();
    EXPECT_EQ(heartbeats_sent(), 1U);
    clock_.advance(video::kHeartbeatInterval);
    runtime_.tick();
    EXPECT_EQ(heartbeats_sent(), 2U);
}

TEST_F(VideoProcessRuntimeTest, StopsOnShutdown) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoShutdown{}));
    EXPECT_TRUE(runtime_.stop_requested());
    EXPECT_TRUE(runtime_.shutdown_received());
}

TEST_F(VideoProcessRuntimeTest, StopsWhenPipeCloses) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.close();
    EXPECT_TRUE(runtime_.stop_requested());
    EXPECT_FALSE(runtime_.shutdown_received());
}

TEST_F(VideoProcessRuntimeTest, StopsWhenHelloOrHeartbeatCannotBeSent) {
    link_.close();
    runtime_.start();
    EXPECT_TRUE(runtime_.stop_requested());
}

TEST_F(VideoProcessRuntimeTest, IgnoresMalformedMessages) {
    runtime_.start();
    runtime_.on_message("{\"type\":\"shutdown\",\"x\":1}");
    runtime_.on_message("garbage");
    EXPECT_FALSE(runtime_.stop_requested());
}

TEST_F(VideoProcessRuntimeTest, AppliesStateFromEngineAndReportsSourceStatus) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{state_with_window()}));
    // 受信スレッドは預けるだけで、取り込みはコントロールスレッドの周期で始める。
    EXPECT_TRUE(sources_.created.empty());
    runtime_.tick();
    ASSERT_EQ(sources_.created.size(), 1U);
    EXPECT_EQ(
        sent_of<video::VideoSourceReport>(),
        (std::vector{video::VideoSourceReport{"src-a", video::SourceStatusEvent::kAcquired}}));

    sources_.source("src-a")->lose();
    runtime_.tick();
    EXPECT_EQ(sent_of<video::VideoSourceReport>().back(),
              (video::VideoSourceReport{"src-a", video::SourceStatusEvent::kLost}));
}

TEST_F(VideoProcessRuntimeTest, SendsPreviewWhileSubscribed) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{state_with_window()}));
    link_.deliver(video::encode_engine_to_video(video::VideoPreviewRequest{true}));
    runtime_.tick();
    sources_.source("src-a")->push(video::make_fake_frame(1, {1920, 1080}));
    // 合成スレッドの代わりに 1 周期を回す。
    (void)pipeline_.compose_tick(1'000'000);
    runtime_.tick();
    ASSERT_EQ(sent_of<video::VideoPreviewFrame>().size(), 1U);
    EXPECT_EQ(renderers_.compositor->composed, 1U);
}

TEST_F(VideoProcessRuntimeTest, LogsSkippedCompositionPeriodsEveryInterval) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{state_with_window()}));
    link_.deliver(video::encode_engine_to_video(video::VideoPreviewRequest{true}));
    runtime_.tick();
    const auto frame_logs = [this] {
        std::vector<std::string> out;
        for (const auto& entry : logger_.entries()) {
            if (entry.message.starts_with("映像のフレームを捨てました")) {
                out.push_back(entry.message);
            }
        }
        return out;
    };
    // 捨てていなければ出さない。
    clock_.advance(kFrameStatsLogInterval);
    runtime_.tick();
    EXPECT_TRUE(frame_logs().empty());

    // 合成スレッドが 0.5 秒遅れた（30 fps で 14 周期を飛ばした）。
    sources_.source("src-a")->push(video::make_fake_frame(1, {1920, 1080}));
    (void)pipeline_.compose_tick(0);
    (void)pipeline_.compose_tick(kQpcFrequency / 2);
    ASSERT_EQ(pipeline_.stats().skipped, 14U);
    // 間隔の途中では出さず、次の間隔の時刻にまとめて出す。
    clock_.advance(kFrameStatsLogInterval / 2);
    runtime_.tick();
    EXPECT_TRUE(frame_logs().empty());
    clock_.advance(kFrameStatsLogInterval / 2);
    runtime_.tick();
    EXPECT_EQ(frame_logs(),
              (std::vector<std::string>{"映像のフレームを捨てました: 合成の遅れで飛ばした周期 "
                                        "14、エンコーダーに渡せずに捨てたフレーム 0（起動から: "
                                        "合成 2、飛ばした周期 14、捨てたフレーム 0）"}));
    // 増えなければ、次の間隔では出さない。
    clock_.advance(kFrameStatsLogInterval);
    runtime_.tick();
    EXPECT_EQ(frame_logs().size(), 1U);
}

TEST_F(VideoProcessRuntimeTest, PassesRecordingRequestsToTheRecorderAndSendsItsReports) {
    constexpr const char* kPath = "C:/v/20261212-101500/01-Program.mp4";
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{state_with_window()}));
    link_.deliver(video::encode_engine_to_video(video::VideoRecordingStart{kPath}));
    runtime_.tick();
    EXPECT_TRUE(runtime_.recording());
    run_recorder_threads();
    runtime_.tick();
    ASSERT_EQ(sent_of<video::VideoRecordingReport>(),
              (std::vector{video::VideoRecordingReport{kPath, video::RecordingEvent::kStarted,
                                                       std::nullopt}}));
    // キャンバスの大きさとフレームレートは番組の状態のものを使う。
    EXPECT_EQ(encoders_.last_canvas, state_with_window().canvas);

    link_.deliver(video::encode_engine_to_video(video::VideoRecordingStop{}));
    runtime_.tick();
    run_recorder_threads();
    runtime_.tick();
    EXPECT_EQ(sent_of<video::VideoRecordingReport>().back(),
              (video::VideoRecordingReport{kPath, video::RecordingEvent::kStopped, std::nullopt}));
    EXPECT_FALSE(runtime_.recording());
    EXPECT_TRUE(storage_.markers.empty());
}

TEST_F(VideoProcessRuntimeTest, PassesRecoveryRequestsToTheRecorder) {
    constexpr const char* kPath = "C:/v/20261212-101500/01-Program.mp4";
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoRecoveryRequest{kPath}));
    runtime_.tick();
    run_recorder_threads();
    runtime_.tick();
    // ファイルがないので開けない。
    EXPECT_EQ(sent_of<video::VideoRecoveryReport>(),
              (std::vector{video::VideoRecoveryReport{kPath, video::RecoveryOutcome::kFailed}}));
}

TEST_F(VideoProcessRuntimeTest, FailsToRecordBeforeAnyStateArrives) {
    constexpr const char* kPath = "C:/v/20261212-101500/01-Program.mp4";
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoRecordingStart{kPath}));
    runtime_.tick();
    EXPECT_FALSE(runtime_.recording());
    EXPECT_EQ(sent_of<video::VideoRecordingReport>(),
              (std::vector{video::VideoRecordingReport{kPath, video::RecordingEvent::kFailed,
                                                       video::RecordingFailure::kEncodeFailed}}));
}

TEST_F(VideoProcessRuntimeTest, StopsRecordingWhenTheCanvasChanges) {
    constexpr const char* kPath = "C:/v/20261212-101500/01-Program.mp4";
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{state_with_window()}));
    link_.deliver(video::encode_engine_to_video(video::VideoRecordingStart{kPath}));
    runtime_.tick();
    run_recorder_threads();
    auto changed = state_with_window();
    changed.canvas = video::VideoCanvas{1280, 720, 30};
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{changed}));
    runtime_.tick();
    run_recorder_threads();
    runtime_.tick();
    EXPECT_EQ(sent_of<video::VideoRecordingReport>().back(),
              (video::VideoRecordingReport{kPath, video::RecordingEvent::kStopped, std::nullopt}));
    EXPECT_FALSE(runtime_.recording());
}

TEST_F(VideoProcessRuntimeTest, StopRecordingClosesTheFileBeforeExit) {
    constexpr const char* kPath = "C:/v/20261212-101500/01-Program.mp4";
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{state_with_window()}));
    link_.deliver(video::encode_engine_to_video(video::VideoRecordingStart{kPath}));
    runtime_.tick();
    run_recorder_threads();
    link_.deliver(video::encode_engine_to_video(video::VideoShutdown{}));
    EXPECT_TRUE(runtime_.shutdown_received());
    // コンポジションルートの終わりの手順の代わり。
    runtime_.stop_recording();
    run_recorder_threads();
    runtime_.send_recording_reports();
    EXPECT_FALSE(runtime_.recording());
    EXPECT_EQ(sent_of<video::VideoRecordingReport>().back(),
              (video::VideoRecordingReport{kPath, video::RecordingEvent::kStopped, std::nullopt}));
}

video::StreamTarget stream_target() {
    return video::StreamTarget{"receiver.example", 9000, 120, video::StreamKeyLength::kAes128, "",
                               "0123456789"};
}

TEST_F(VideoProcessRuntimeTest, PassesStreamRequestsToTheStreamerAndSendsItsReports) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{state_with_window()}));
    link_.deliver(video::encode_engine_to_video(video::VideoStreamStart{stream_target()}));
    runtime_.tick();
    run_recorder_threads();
    runtime_.tick();
    EXPECT_EQ(publishers_.last_target, stream_target());
    EXPECT_EQ(sent_of<video::VideoStreamReport>(),
              (std::vector{video::VideoStreamReport{video::StreamEvent::kStarted, std::nullopt}}));
    // エンコーダーは番組の状態のキャンバスで作る。
    EXPECT_EQ(streamer_.media_request(), state_with_window().canvas);
    run_recorder_threads();
    EXPECT_EQ(encoders_.last_canvas, state_with_window().canvas);

    link_.deliver(video::encode_engine_to_video(video::VideoStreamStop{}));
    runtime_.tick();
    run_recorder_threads();
    runtime_.tick();
    EXPECT_EQ(sent_of<video::VideoStreamReport>().back(),
              (video::VideoStreamReport{video::StreamEvent::kStopped, std::nullopt}));
    // 宛先と passphrase はログに出さない。
    for (const auto& entry : logger_.entries()) {
        EXPECT_EQ(entry.message.find("0123456789"), std::string::npos);
    }
}

TEST_F(VideoProcessRuntimeTest, RunsConnectionTest) {
    link_.set_listener(&runtime_);
    runtime_.start();
    publishers_.connect_error = video::StreamFailure::kConnectFailed;
    link_.deliver(video::encode_engine_to_video(video::VideoStreamTest{stream_target()}));
    runtime_.tick();
    run_recorder_threads();
    runtime_.tick();
    EXPECT_EQ(sent_of<video::VideoStreamReport>(),
              (std::vector{video::VideoStreamReport{video::StreamEvent::kTestFailed,
                                                    video::StreamFailure::kConnectFailed}}));
}

TEST_F(VideoProcessRuntimeTest, FailsToStreamBeforeAnyStateArrives) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoStreamStart{stream_target()}));
    runtime_.tick();
    EXPECT_EQ(publishers_.connects, 0);
    EXPECT_EQ(sent_of<video::VideoStreamReport>(),
              (std::vector{video::VideoStreamReport{video::StreamEvent::kFailed,
                                                    video::StreamFailure::kEncodeFailed}}));
}

TEST_F(VideoProcessRuntimeTest, StopsStreamWhenTheCanvasChangesAndOnShutdown) {
    link_.set_listener(&runtime_);
    runtime_.start();
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{state_with_window()}));
    link_.deliver(video::encode_engine_to_video(video::VideoStreamStart{stream_target()}));
    runtime_.tick();
    run_recorder_threads();
    auto changed = state_with_window();
    changed.canvas = video::VideoCanvas{1280, 720, 30};
    link_.deliver(video::encode_engine_to_video(video::VideoStateUpdate{changed}));
    runtime_.tick();
    run_recorder_threads();
    runtime_.tick();
    EXPECT_EQ(sent_of<video::VideoStreamReport>().back(),
              (video::VideoStreamReport{video::StreamEvent::kStopped, std::nullopt}));
    EXPECT_FALSE(streamer_.active());

    link_.deliver(video::encode_engine_to_video(video::VideoStreamStart{stream_target()}));
    runtime_.tick();
    run_recorder_threads();
    EXPECT_TRUE(streamer_.active());
    runtime_.stop_recording();
    EXPECT_FALSE(streamer_.active());
}

TEST_F(VideoProcessRuntimeTest, RetriesRendererUntilTheDeviceCanBeCreated) {
    renderers_.fail = true;
    runtime_.start();
    EXPECT_EQ(renderers_.created, 1);
    runtime_.tick();
    EXPECT_EQ(renderers_.created, 1);
    clock_.advance(kRendererRetryInterval);
    renderers_.fail = false;
    runtime_.tick();
    EXPECT_EQ(renderers_.created, 2);
    runtime_.tick();
    EXPECT_EQ(renderers_.created, 2);
}

TEST_F(VideoProcessRuntimeTest, RebuildsRendererAfterDeviceLoss) {
    runtime_.start();
    pipeline_.set_preview_enabled(true);
    renderers_.compositor->failure = video::VideoIoError::kDeviceLost;
    (void)pipeline_.compose_tick(1'000'000);
    ASSERT_TRUE(pipeline_.device_lost());
    runtime_.tick();
    EXPECT_EQ(renderers_.created, 2);
    EXPECT_FALSE(pipeline_.device_lost());
}

}  // namespace
}  // namespace vocroz::pa_video
