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

#include "video_constants.h"
#include "video_process_runtime.h"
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

    VideoProcessRuntime runtime(VideoProcessRuntime::Ports{*link.value(), feed, clock_, *logger_});
    link.value()->set_listener(&runtime);
    runtime.start();
    logger_->log(common::LogLevel::kInfo, "映像のプロセスを起動しました");
    while (!runtime.stop_requested()) {
        runtime.tick();
        std::this_thread::sleep_for(kControlTickInterval);
    }
    link.value()->set_listener(nullptr);
    if (!runtime.shutdown_received()) {
        logger_->log(common::LogLevel::kWarning, "pa-engine とのパイプが切れたため終了します");
        return kExitFatal;
    }
    logger_->log(common::LogLevel::kInfo, "映像のプロセスを終了しました");
    return kExitOk;
}

}  // namespace vocroz::pa_video
