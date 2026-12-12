// SPDX-License-Identifier: AGPL-3.0-only
//
// video_recorder_desk.h の実装。

#include "video_recorder_desk.h"

#include <string_view>

#include "vocroz/control_protocol/events.h"
#include "vocroz/session/entity_ids.h"
#include "vocroz/video/recording_paths.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::VideoProcessState;
using cp::VideoRecorderResult;
using cp::VideoRecorderState;

// 結果ごとの通知の種別。理由ごとに別の文言にするので、種別を分ける（UI は状態の正規名を
// 表示しない）。
const char* notice_code_of(VideoRecorderResult result) noexcept {
    switch (result) {
        case VideoRecorderResult::kDiskFull:
            return "video_recording_disk_full";
        case VideoRecorderResult::kWriteStalled:
            return "video_recording_write_stalled";
        case VideoRecorderResult::kEncoderUnavailable:
            return "video_recording_encoder_unavailable";
        case VideoRecorderResult::kProcessFailed:
            return "video_recording_process_failed";
        case VideoRecorderResult::kFolderUnavailable:
            return "video_recording_folder_unavailable";
        case VideoRecorderResult::kOk:
        case VideoRecorderResult::kWriteFailed:
        case VideoRecorderResult::kEncodeFailed:
        case VideoRecorderResult::kDeviceLost:
            return "video_recording_failed";
    }
    return "video_recording_failed";
}

// 録画のファイルのパスから、テイクのフォルダの名前を取り出す（区切りは / と \ のどちらも）。
std::string take_of(std::string_view path) {
    const auto file = path.find_last_of("/\\");
    if (file == std::string_view::npos || file == 0) {
        return {};
    }
    const auto folder = path.find_last_of("/\\", file - 1);
    const auto begin = folder == std::string_view::npos ? 0 : folder + 1;
    return std::string(path.substr(begin, file - begin));
}

}  // namespace

cp::VideoRecorderResult video_recorder_result_of(video::RecordingFailure failure) noexcept {
    switch (failure) {
        case video::RecordingFailure::kDiskFull:
            return VideoRecorderResult::kDiskFull;
        case video::RecordingFailure::kWriteFailed:
            return VideoRecorderResult::kWriteFailed;
        case video::RecordingFailure::kWriteStalled:
            return VideoRecorderResult::kWriteStalled;
        case video::RecordingFailure::kEncoderUnavailable:
            return VideoRecorderResult::kEncoderUnavailable;
        case video::RecordingFailure::kEncodeFailed:
            return VideoRecorderResult::kEncodeFailed;
        case video::RecordingFailure::kDeviceLost:
            return VideoRecorderResult::kDeviceLost;
    }
    return VideoRecorderResult::kWriteFailed;
}

VideoRecorderDesk::VideoRecorderDesk(UiEventSink& ui, VideoProcessControl& process)
    : ui_(ui), process_(process) {
    info_.entity_id = kVideoRecorderEntityId;
    info_.revision = 1;
}

VideoRecorderDesk::CommandResult VideoRecorderDesk::set_recording(bool recording,
                                                                  const std::string& media_folder) {
    if (recording == this->recording()) {
        return info_.revision;
    }
    if (!recording) {
        process_.stop_recording();
        // ファイルを閉じ終えた知らせ（OK か失敗）は後で届き、結果はそのときに記録する。
        info_.state = VideoRecorderState::kStopped;
        ++info_.revision;
        publish();
        return info_.revision;
    }
    process_.ensure_started();
    if (process_.state() == VideoProcessState::kFailed) {
        // 自動の再起動の上限を超えて止めた映像のプロセスは、オペレーターが起動し直すまで動かない。
        info_.take.reset();
        finish(VideoRecorderResult::kProcessFailed);
        return info_.revision;
    }
    auto target = process_.start_recording(media_folder);
    if (!target) {
        info_.take.reset();
        finish(target.error());
        return info_.revision;
    }
    info_.state = VideoRecorderState::kRecording;
    info_.take = target.value().take;
    info_.last_result.reset();
    path_ = target.value().path;
    open_ = true;
    seen_running_ = process_.state() == VideoProcessState::kRunning;
    ++info_.revision;
    publish();
    return info_.revision;
}

void VideoRecorderDesk::on_report(const video::VideoRecordingReport& report) {
    if (!open_ || report.path != path_) {
        return;
    }
    switch (report.event) {
        case video::RecordingEvent::kStarted:
            return;
        case video::RecordingEvent::kStopped:
            // 止める求めの後か、pa-video が自分で止めた（キャンバスの変更）。どちらもファイルは
            // 正しく閉じた。
            open_ = false;
            info_.state = VideoRecorderState::kStopped;
            info_.last_result = VideoRecorderResult::kOk;
            ++info_.revision;
            publish();
            return;
        case video::RecordingEvent::kFailed:
            open_ = false;
            finish(report.failure ? video_recorder_result_of(*report.failure)
                                  : VideoRecorderResult::kWriteFailed);
            return;
    }
}

void VideoRecorderDesk::recover(const std::vector<std::string>& paths) {
    bool started = false;
    for (const auto& path : paths) {
        if (!video::is_valid_recording_path(path)) {
            continue;
        }
        if (!started) {
            process_.ensure_started();
            started = true;
        }
        process_.recover_recording(path);
    }
}

void VideoRecorderDesk::on_recovery(const video::VideoRecoveryReport& report) {
    cp::Notice notice;
    switch (report.outcome) {
        case video::RecoveryOutcome::kComplete:
        case video::RecoveryOutcome::kTruncated:
            notice.severity = cp::NoticeSeverity::kInfo;
            notice.code = "video_recording_recovered";
            break;
        case video::RecoveryOutcome::kUnreadable:
        case video::RecoveryOutcome::kFailed:
            notice.severity = cp::NoticeSeverity::kWarning;
            notice.code = "video_recording_unrecoverable";
            break;
    }
    notice.params["take"] = take_of(report.path);
    ui_.publish(notice);
}

void VideoRecorderDesk::on_process_state(VideoProcessState state) {
    if (state == VideoProcessState::kRunning) {
        seen_running_ = true;
        return;
    }
    const bool was_running = seen_running_;
    seen_running_ = false;
    if (!open_ || (state != VideoProcessState::kFailed && !was_running)) {
        return;
    }
    open_ = false;
    if (was_running) {
        // 書きかけのファイルは目印が残っている。次に接続したときに、最後の完全な 1 秒までに
        // 切り詰める。一度も動かないまま FAILED になったなら、ファイルはまだない。
        process_.recover_recording(path_);
    }
    finish(VideoRecorderResult::kProcessFailed);
}

void VideoRecorderDesk::publish() const {
    ui_.publish(cp::VideoRecorderUpdated{info_});
}

void VideoRecorderDesk::finish(VideoRecorderResult result) {
    info_.state = VideoRecorderState::kStopped;
    info_.last_result = result;
    ++info_.revision;
    publish();
    cp::Notice notice;
    notice.severity = cp::NoticeSeverity::kWarning;
    notice.code = notice_code_of(result);
    if (info_.take) {
        notice.params["take"] = *info_.take;
    }
    ui_.publish(notice);
}

}  // namespace vocroz::session
