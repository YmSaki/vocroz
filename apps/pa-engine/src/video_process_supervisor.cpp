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

void VideoProcessSupervisor::update_state(const video::VideoProgramState& state) {
    program_state_ = state;
    if (state_ == VideoProcessState::kRunning) {
        send(video::VideoStateUpdate{state});
    }
}

void VideoProcessSupervisor::set_preview_enabled(bool enabled) {
    if (preview_enabled_ == enabled) {
        return;
    }
    preview_enabled_ = enabled;
    if (!enabled) {
        latest_preview_.reset();
    }
    if (state_ == VideoProcessState::kRunning) {
        send(video::VideoPreviewRequest{enabled});
    }
}

common::Result<session::VideoRecordingTarget, control_protocol::VideoRecorderResult>
VideoProcessSupervisor::start_recording(const std::string& media_folder) {
    if (!ports_.recording_targets) {
        return common::make_unexpected(control_protocol::VideoRecorderResult::kFolderUnavailable);
    }
    auto target = ports_.recording_targets(media_folder);
    if (!target) {
        return target;
    }
    if (state_ == VideoProcessState::kRunning) {
        send(video::VideoRecordingStart{target.value().path});
    } else {
        // 起動中は接続（hello）を待ってから送る。pa-video は状態を持たないので、接続の前に
        // 送っても受け取れない。
        pending_recording_start_ = target.value().path;
    }
    return target;
}

void VideoProcessSupervisor::stop_recording() {
    if (pending_recording_start_) {
        // まだ送っていない開始の求めは、送らずに取り消す。
        pending_recording_start_.reset();
        return;
    }
    if (state_ == VideoProcessState::kRunning) {
        send(video::VideoRecordingStop{});
    }
}

void VideoProcessSupervisor::recover_recording(const std::string& path) {
    if (state_ == VideoProcessState::kRunning) {
        send(video::VideoRecoveryRequest{path});
    } else {
        pending_recoveries_.push_back(path);
    }
}

void VideoProcessSupervisor::start_stream(const video::StreamTarget& target) {
    if (state_ == VideoProcessState::kRunning) {
        send(video::VideoStreamStart{target});
    } else {
        pending_streams_.emplace_back(video::VideoStreamStart{target});
    }
}

void VideoProcessSupervisor::stop_stream() {
    if (state_ == VideoProcessState::kRunning) {
        send(video::VideoStreamStop{});
    } else if (!pending_streams_.empty()) {
        // 覚えている開始の求めの後に送る。何も覚えていなければ、止める外部出力はない。
        pending_streams_.emplace_back(video::VideoStreamStop{});
    }
}

void VideoProcessSupervisor::test_stream(const video::StreamTarget& target) {
    if (state_ == VideoProcessState::kRunning) {
        send(video::VideoStreamTest{target});
    } else {
        pending_streams_.emplace_back(video::VideoStreamTest{target});
    }
}

std::optional<std::string> VideoProcessSupervisor::take_preview() {
    return std::exchange(latest_preview_, std::nullopt);
}

void VideoProcessSupervisor::send_all() {
    if (program_state_) {
        send(video::VideoStateUpdate{*program_state_});
    }
    // pa-video はプレビューを作らない状態で起動するので、購読しているときだけ送る。
    if (preview_enabled_) {
        send(video::VideoPreviewRequest{true});
    }
    // 録画の開始は番組の状態の後に送る。pa-video は番組の状態（キャンバス）が届いてから
    // 録画を始められる。
    if (pending_recording_start_) {
        send(video::VideoRecordingStart{*std::exchange(pending_recording_start_, std::nullopt)});
    }
    for (auto& path : std::exchange(pending_recoveries_, {})) {
        send(video::VideoRecoveryRequest{std::move(path)});
    }
    // 外部出力も番組の状態（キャンバス）の後に送る。録画と同じく、キャンバスが届いてから始められる。
    for (const auto& message : std::exchange(pending_streams_, {})) {
        send(message);
    }
}

void VideoProcessSupervisor::send(const video::EngineToVideoMessage& message) {
    // 送れないのはパイプが切れたときで、heartbeat の途切れで気付いて起動し直し、接続したときに
    // 全体を送り直す。
    if (!ports_.link.send(video::encode_engine_to_video(message))) {
        ports_.logger.log(common::LogLevel::kWarning, "映像のプロセスへ状態を送れません");
    }
}

void VideoProcessSupervisor::on_link_message(std::string_view message) {
    auto decoded = video::decode_video_to_engine(message);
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
        // 起動し直した pa-video は何も描いていないので、番組の状態を送り直す。
        send_all();
        return;
    }
    if (state_ != VideoProcessState::kRunning) {
        // 接続（hello）の前の知らせは、どの状態に対するものか分からないので捨てる。
        return;
    }
    if (std::holds_alternative<video::VideoHeartbeat>(decoded.value())) {
        deadline_ = now + video::kHeartbeatTimeout;
    } else if (const auto* report = std::get_if<video::VideoSourceReport>(&decoded.value())) {
        if (listener_.on_source_event) {
            listener_.on_source_event(report->source_id, report->event);
        }
    } else if (auto* preview = std::get_if<video::VideoPreviewFrame>(&decoded.value())) {
        // 購読をやめた後に届いた送り残しは捨てる。
        if (preview_enabled_) {
            latest_preview_ = std::move(preview->jpeg_base64);
        }
    } else if (const auto* recording = std::get_if<video::VideoRecordingReport>(&decoded.value())) {
        if (listener_.on_recording_report) {
            listener_.on_recording_report(*recording);
        }
    } else if (const auto* recovery = std::get_if<video::VideoRecoveryReport>(&decoded.value())) {
        if (listener_.on_recovery_report) {
            listener_.on_recovery_report(*recovery);
        }
    } else if (const auto* stream = std::get_if<video::VideoStreamReport>(&decoded.value())) {
        if (listener_.on_stream_report) {
            listener_.on_stream_report(*stream);
        }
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
    latest_preview_.reset();
    ports_.logger.log(common::LogLevel::kWarning, reason);
    const auto now = ports_.clock.now();
    while (!restarts_.empty() && now - restarts_.front() >= kVideoRestartWindow) {
        restarts_.pop_front();
    }
    if (restarts_.size() >= kVideoMaxRestarts) {
        ports_.logger.log(common::LogLevel::kError,
                          "映像のプロセスが繰り返し停止したため、起動し直すのをやめました");
        // 起動し直さないので、接続を待っていた求めは届かない。録画は session が失敗として
        // 扱い、復旧は次に起動したとき（restart() か pa-engine の次の起動）に任せる。
        pending_recording_start_.reset();
        pending_streams_.clear();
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
