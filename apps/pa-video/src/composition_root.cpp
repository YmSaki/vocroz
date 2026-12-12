// SPDX-License-Identifier: AGPL-3.0-only
//
// composition_root.h の実装。

#include "composition_root.h"

#include <filesystem>
#include <string>
#include <thread>

#include <windows.h>

#include "vocroz/ipc/factories.h"
#include "vocroz/persistence/factories.h"
#include "vocroz/video/audio_feed_reader.h"
#include "vocroz/video/audio_feed_ring.h"
#include "vocroz/video/video_pipeline.h"
#include "vocroz/video/video_recorder.h"
#include "vocroz/video_io/factories.h"
#include "vocroz/win32_support/com_utils.h"

#include "video_constants.h"
#include "video_process_runtime.h"
#include "win/video_io_devices.h"
#include "win/win32_compose_thread.h"
#include "win/win32_recorder_threads.h"
#include "win/win32_shared_memory_view.h"

namespace vocroz::pa_video {
namespace {

[[nodiscard]] std::filesystem::path data_dir_of(const LaunchOptions& options) {
    return std::filesystem::path{std::u8string(options.data_dir.begin(), options.data_dir.end())};
}

}  // namespace

CompositionRoot::CompositionRoot(const LaunchOptions& options)
    : options_(options),
      logger_(persistence::make_rotating_file_logger(
          persistence::LogOptions{.directory = persistence::log_directory(data_dir_of(options)),
                                  .base_name = "pa-video",
                                  .min_level = options.log_level})) {
    // 落ちたときにエラー報告の画面を出して止まったままにならないようにする。pa-engine は
    // 終了に気付いて起動し直す（ジョブオブジェクトの DIE_ON_UNHANDLED_EXCEPTION と同じ目的）。
    ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
}

CompositionRoot::~CompositionRoot() = default;

int CompositionRoot::run() {
    // Windows Graphics Capture の対象の作成と WIC の生成に COM が要る（コントロールスレッド）。
    const win32_support::ComApartment com;
    if (!com.is_ready()) {
        logger_->log(common::LogLevel::kError, "COM を初期化できません");
        return kExitFatal;
    }
    auto memory = win::Win32SharedMemoryView::open(options_.audio_feed_handle);
    if (!memory) {
        logger_->log(common::LogLevel::kError, "録画と外部出力の音声の共有メモリを開けません");
        return kExitFatal;
    }
    auto ring = video::AudioFeedRing::attach(memory->memory());
    if (!ring) {
        logger_->log(common::LogLevel::kError, "録画と外部出力の音声のリングにつなげません");
        return kExitFatal;
    }
    video::AudioFeedReader feed(ring.value());

    const auto pipe_name = ipc::video_pipe_name(data_dir_of(options_));
    if (!pipe_name) {
        logger_->log(common::LogLevel::kError, "pa-engine とのパイプの名前を決められません");
        return kExitFatal;
    }
    auto link = ipc::connect_pipe_client(pipe_name.value(), kConnectTimeout, *logger_);
    if (!link) {
        logger_->log(common::LogLevel::kError, "pa-engine とのパイプにつなげません");
        return kExitFatal;
    }

    // 合成の部品は、runtime.start() が GPU のデバイスを作ってから注入する。それまでは空の部品で、
    // 合成スレッドは何も描かない。
    win::VideoIoDevices devices;
    video::VideoPipeline pipeline(devices, video::VideoPipeline::Renderer{}, win::qpc_frequency());
    const auto storage = video_io::make_win32_recording_storage();
    video::VideoRecorder recorder(
        video::VideoRecorder::Ports{feed, pipeline.encoder_queue(), devices, *storage},
        win::qpc_frequency());
    VideoProcessRuntime runtime(
        VideoProcessRuntime::Ports{*link.value(), clock_, *logger_, pipeline, devices, recorder});
    link.value()->set_listener(&runtime);
    runtime.start();
    auto compose = win::Win32ComposeThread::start(pipeline);
    auto recorder_threads = win::Win32RecorderThreads::start(recorder);
    if (!compose || !recorder_threads) {
        recorder_threads.reset();
        compose.reset();
        link.value()->set_listener(nullptr);
        logger_->log(common::LogLevel::kError, "合成スレッドかエンコードスレッドを始められません");
        return kExitFatal;
    }
    logger_->log(common::LogLevel::kInfo, "映像のプロセスを起動しました");
    while (!runtime.stop_requested()) {
        runtime.tick();
        std::this_thread::sleep_for(kControlTickInterval);
    }
    if (runtime.shutdown_received() && runtime.recording()) {
        // 録画中に終了を求められた。索引を書いてファイルを正しく閉じるまで、上限まで待つ。
        // 間に合わなければ目印が残り、次の起動時に復旧する。
        runtime.stop_recording();
        const auto deadline = clock_.now() + kRecordingCloseTimeout;
        while (runtime.recording() && clock_.now() < deadline) {
            std::this_thread::sleep_for(kControlTickInterval);
            runtime.send_recording_reports();
        }
        if (runtime.recording()) {
            logger_->log(common::LogLevel::kWarning,
                         "録画のファイルを閉じ終える前に終了します。次の起動時に復旧します");
        }
    }
    // 合成スレッドとエンコードスレッドを止めてから、録画、パイプライン、ソースを破棄する。
    recorder_threads.reset();
    compose.reset();
    link.value()->set_listener(nullptr);
    if (!runtime.shutdown_received()) {
        logger_->log(common::LogLevel::kWarning, "pa-engine とのパイプが切れたため終了します");
        return kExitFatal;
    }
    logger_->log(common::LogLevel::kInfo, "映像のプロセスを終了しました");
    return kExitOk;
}

}  // namespace vocroz::pa_video
