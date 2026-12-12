// SPDX-License-Identifier: AGPL-3.0-only
//
// video_process_supervisor.h の実装。

#include "video_process_supervisor.h"

#include <utility>
#include <variant>

#include "vocroz/video/link_codec.h"
#include "vocroz/video/link_messages.h"

namespace vocroz::engine {
namespace {

using control_protocol::VideoProcessState;

}  // namespace

VideoProcessSupervisor::VideoProcessSupervisor(Ports ports, Listener listener)
    : ports_(ports), listener_(std::move(listener)) {}

VideoProcessSupervisor::~VideoProcessSupervisor() {
    // 破棄の途中では知らせ先がもうないことがあるので、プロセスを止めるだけにする。
    stop_process();
}

void VideoProcessSupervisor::ensure_started() {
    if (state_ != VideoProcessState::kStopped) {
        return;
    }
    launch();
}

void VideoProcessSupervisor::restart() {
    if (state_ != VideoProcessState::kStopped && state_ != VideoProcessState::kFailed) {
        return;
    }
    // オペレーターが確かめてから起動し直すので、自動の再起動の回数を数え直す。
    restarts_.clear();
    ports_.logger.log(common::LogLevel::kInfo, "映像のプロセスを起動し直します");
    launch();
}

void VideoProcessSupervisor::on_link_message(std::string_view message) {
    const auto decoded = video::decode_video_to_engine(message);
    if (!decoded) {
        // 中身は記録しない（ログに相手のプロセスの任意の文字列を出さない）。
        ports_.logger.log(common::LogLevel::kWarning,
                          "映像のプロセスからの不正なメッセージを捨てました");
        return;
    }
    if (process_ == nullptr) {
        // 止めた後か、終わらせたプロセスの送り残し。
        return;
    }
    const auto now = ports_.clock.now();
    if (const auto* hello = std::get_if<video::VideoHello>(&decoded.value())) {
        if (state_ != VideoProcessState::kStarting) {
            return;
        }
        if (hello->protocol_version != video::kLinkProtocolVersion) {
            // 別の版の pa-video とは状態を送り合えない。同じフォルダから起動しているので、
            // 起動し直しても直らないが、上限を超えれば FAILED で止まる。
            process_->terminate();
            handle_failure("映像のプロセスのメッセージの版が違います");
            return;
        }
        deadline_ = now + video::kHeartbeatTimeout;
        set_state(VideoProcessState::kRunning);
        ports_.logger.log(common::LogLevel::kInfo, "映像のプロセスが接続しました");
        return;
    }
    if (std::holds_alternative<video::VideoHeartbeat>(decoded.value()) &&
        state_ == VideoProcessState::kRunning) {
        deadline_ = now + video::kHeartbeatTimeout;
    }
}

void VideoProcessSupervisor::tick() {
    if (process_ == nullptr) {
        return;
    }
    if (process_->has_exited()) {
        handle_failure("映像のプロセスが終了しました");
        return;
    }
    if (ports_.clock.now() >= deadline_) {
        // ハングしたプロセスは待っても応答しないので、強制的に終わらせる。
        process_->terminate();
        handle_failure(state_ == VideoProcessState::kStarting
                           ? "映像のプロセスが起動の応答をしないため、終了させました"
                           : "映像のプロセスが応答しないため、終了させました");
    }
}

void VideoProcessSupervisor::stop() {
    stop_process();
    if (state_ != VideoProcessState::kStopped) {
        set_state(VideoProcessState::kStopped);
    }
}

void VideoProcessSupervisor::stop_process() {
    if (process_ != nullptr) {
        // 自分で終わってもらう。録画中なら（V7）ファイルを閉じられるように。
        (void)ports_.link.send(video::encode_engine_to_video(video::VideoShutdown{}));
        if (!process_->wait_for_exit(kVideoStopTimeout)) {
            process_->terminate();
        }
        process_.reset();
    }
}

void VideoProcessSupervisor::launch() {
    // 起動の前に STARTING を知らせる。呼び出し側は pa-video が使う資源をここで用意する。
    set_state(VideoProcessState::kStarting);
    auto process = ports_.launcher.launch();
    if (!process) {
        handle_failure(process.error() == VideoLaunchError::kExecutableMissing
                           ? "映像のプロセスの実行ファイルが見つかりません"
                           : "映像のプロセスを起動できません");
        return;
    }
    process_ = std::move(process).value();
    deadline_ = ports_.clock.now() + kVideoStartTimeout;
    ports_.logger.log(common::LogLevel::kInfo, "映像のプロセスを起動しました");
}

void VideoProcessSupervisor::handle_failure(std::string_view reason) {
    process_.reset();
    ports_.logger.log(common::LogLevel::kWarning, reason);
    const auto now = ports_.clock.now();
    while (!restarts_.empty() && now - restarts_.front() >= kVideoRestartWindow) {
        restarts_.pop_front();
    }
    if (restarts_.size() >= kVideoMaxRestarts) {
        ports_.logger.log(common::LogLevel::kError,
                          "映像のプロセスが繰り返し停止したため、起動し直すのをやめました");
        set_state(VideoProcessState::kFailed);
        if (listener_.on_failed) {
            listener_.on_failed();
        }
        return;
    }
    restarts_.push_back(now);
    // 再起動では、録画と外部出力は止まった状態から始める（pa-video は状態を持たないので、
    // 状態を送り直す WP で、止まった状態を送る）。
    launch();
}

void VideoProcessSupervisor::set_state(VideoProcessState state) {
    if (state_ == state) {
        return;
    }
    state_ = state;
    if (listener_.on_state_changed) {
        listener_.on_state_changed(state);
    }
}

}  // namespace vocroz::engine
