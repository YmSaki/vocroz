// SPDX-License-Identifier: AGPL-3.0-only
//
// video_output_desk.h の実装。

#include "video_output_desk.h"

#include <algorithm>
#include <utility>

#include "vocroz/control_protocol/constants.h"
#include "vocroz/control_protocol/events.h"
#include "vocroz/session/entity_ids.h"

#include "detail/revision_utils.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::ErrorCode;
using cp::VideoOutputResult;
using cp::VideoOutputState;

// UI から受ける値（control-protocol）と pa-video へ渡す値（video）の範囲は同じ規則。どちらかを
// 変えたら、もう一方も変える。
static_assert(cp::kMaxVideoOutputHostBytes == video::kMaxStreamHostBytes);
static_assert(cp::kMinVideoOutputLatencyMs == video::kMinStreamLatencyMs);
static_assert(cp::kMaxVideoOutputLatencyMs == video::kMaxStreamLatencyMs);
static_assert(cp::kDefaultVideoOutputLatencyMs == video::kDefaultStreamLatencyMs);
static_assert(cp::kMaxVideoOutputStreamIdBytes == video::kMaxStreamIdBytes);
static_assert(cp::kMinVideoOutputPassphraseBytes == video::kMinStreamPassphraseBytes);
static_assert(cp::kMaxVideoOutputPassphraseBytes == video::kMaxStreamPassphraseBytes);

video::StreamKeyLength key_length_of(cp::VideoOutputKeyLength length) noexcept {
    switch (length) {
        case cp::VideoOutputKeyLength::kAes128:
            return video::StreamKeyLength::kAes128;
        case cp::VideoOutputKeyLength::kAes256:
            return video::StreamKeyLength::kAes256;
    }
    return video::StreamKeyLength::kAes128;
}

video::StreamTarget settings_of(const cp::VideoOutputConfig& config) {
    video::StreamTarget target;
    target.host = config.host;
    target.port = config.port;
    target.latency_ms = config.latency_ms;
    target.key_length = key_length_of(config.key_length);
    target.stream_id = config.stream_id;
    return target;
}

// 結果ごとの通知の種別。理由ごとに別の文言にするので、種別を分ける（UI は状態の正規名を
// 表示しない）。接続テストの失敗も同じ種別で知らせる（直し方が同じため）。
const char* notice_code_of(VideoOutputResult result) noexcept {
    switch (result) {
        case VideoOutputResult::kResolveFailed:
            return "video_output_resolve_failed";
        case VideoOutputResult::kConnectFailed:
            return "video_output_connect_failed";
        case VideoOutputResult::kRejected:
            return "video_output_rejected";
        case VideoOutputResult::kConnectionLost:
            return "video_output_connection_lost";
        case VideoOutputResult::kEncoderUnavailable:
            return "video_output_encoder_unavailable";
        case VideoOutputResult::kProcessFailed:
            return "video_output_process_failed";
        case VideoOutputResult::kOk:
        case VideoOutputResult::kEncodeFailed:
        case VideoOutputResult::kDeviceLost:
            return "video_output_failed";
    }
    return "video_output_failed";
}

}  // namespace

VideoOutputResult video_output_result_of(video::StreamFailure failure) noexcept {
    switch (failure) {
        case video::StreamFailure::kResolveFailed:
            return VideoOutputResult::kResolveFailed;
        case video::StreamFailure::kConnectFailed:
            return VideoOutputResult::kConnectFailed;
        case video::StreamFailure::kRejected:
            return VideoOutputResult::kRejected;
        case video::StreamFailure::kConnectionLost:
            return VideoOutputResult::kConnectionLost;
        case video::StreamFailure::kEncoderUnavailable:
            return VideoOutputResult::kEncoderUnavailable;
        case video::StreamFailure::kEncodeFailed:
            return VideoOutputResult::kEncodeFailed;
        case video::StreamFailure::kDeviceLost:
            return VideoOutputResult::kDeviceLost;
    }
    return VideoOutputResult::kConnectionLost;
}

VideoOutputDesk::VideoOutputDesk(UiEventSink& ui, VideoProcessControl& process)
    : ui_(ui), process_(process) {
    info_.entity_id = kVideoOutputEntityId;
    info_.revision = 1;
}

VideoOutputDesk::~VideoOutputDesk() {
    wipe_passphrase();
}

bool VideoOutputDesk::active() const noexcept {
    return info_.state == VideoOutputState::kConnecting ||
           info_.state == VideoOutputState::kRunning;
}

bool VideoOutputDesk::restore(const cp::VideoOutputConfig& config,
                              std::optional<std::string> passphrase) {
    bool reset = false;
    if (video::is_valid_stream_settings(settings_of(config))) {
        info_.config = config;
    } else {
        info_.config = cp::VideoOutputConfig{};
        reset = true;
    }
    wipe_passphrase();
    if (passphrase && video::is_valid_stream_passphrase(*passphrase)) {
        passphrase_ = std::move(passphrase);
    } else if (passphrase) {
        std::fill(passphrase->begin(), passphrase->end(), '\0');
        reset = true;
    }
    info_.passphrase_configured = passphrase_.has_value();
    info_.state = VideoOutputState::kStopped;
    info_.last_result.reset();
    return reset;
}

VideoOutputDesk::CommandResult VideoOutputDesk::set_config(const cp::VideoOutputConfig& config) {
    if (info_.state != VideoOutputState::kStopped ||
        !video::is_valid_stream_settings(settings_of(config))) {
        return common::make_unexpected(ErrorCode::kInvalidState);
    }
    if (info_.config != config) {
        info_.config = config;
        // 宛先が変われば前の結果はもう当てはまらない。
        info_.last_result.reset();
        detail::bump_revision(info_.revision);
        publish();
    }
    return info_.revision;
}

VideoOutputDesk::CommandResult VideoOutputDesk::set_passphrase(const std::string& passphrase) {
    if (info_.state != VideoOutputState::kStopped ||
        !video::is_valid_stream_passphrase(passphrase)) {
        return common::make_unexpected(ErrorCode::kInvalidState);
    }
    wipe_passphrase();
    passphrase_ = passphrase;
    info_.passphrase_configured = true;
    info_.last_result.reset();
    detail::bump_revision(info_.revision);
    publish();
    return info_.revision;
}

VideoOutputDesk::CommandResult VideoOutputDesk::set_running(bool running) {
    if (!running) {
        if (active()) {
            process_.stop_stream();
            // 止めた知らせ（kStopped）は後で届くが、止める求めを出した時点で止めた状態にする。
            info_.state = VideoOutputState::kStopped;
            detail::bump_revision(info_.revision);
            publish();
        }
        return info_.revision;
    }
    if (active()) {
        return info_.revision;
    }
    const auto stream_target = target();
    if (info_.state == VideoOutputState::kTesting || !stream_target) {
        // 宛先か passphrase がなければ始めない（平文では送らない）。
        return common::make_unexpected(ErrorCode::kInvalidState);
    }
    if (!start_process()) {
        finish(VideoOutputResult::kProcessFailed);
        return info_.revision;
    }
    process_.start_stream(*stream_target);
    ++pending_starts_;
    info_.state = VideoOutputState::kConnecting;
    info_.last_result.reset();
    detail::bump_revision(info_.revision);
    publish();
    return info_.revision;
}

VideoOutputDesk::CommandResult VideoOutputDesk::test() {
    const auto stream_target = target();
    if (info_.state != VideoOutputState::kStopped || !stream_target) {
        return common::make_unexpected(ErrorCode::kInvalidState);
    }
    if (!start_process()) {
        finish(VideoOutputResult::kProcessFailed);
        return info_.revision;
    }
    process_.test_stream(*stream_target);
    ++pending_tests_;
    info_.state = VideoOutputState::kTesting;
    info_.last_result.reset();
    detail::bump_revision(info_.revision);
    publish();
    return info_.revision;
}

void VideoOutputDesk::on_report(const video::VideoStreamReport& report) {
    switch (report.event) {
        case video::StreamEvent::kStarted:
            // 終わりの知らせを待つ求めが今の 1 つだけなら、今の求めのもの。
            if (pending_starts_ == 1 && info_.state == VideoOutputState::kConnecting) {
                info_.state = VideoOutputState::kRunning;
                info_.last_result = VideoOutputResult::kOk;
                detail::bump_revision(info_.revision);
                publish();
            }
            return;
        case video::StreamEvent::kStopped:
        case video::StreamEvent::kFailed:
            if (pending_starts_ == 0) {
                return;
            }
            --pending_starts_;
            if (pending_starts_ != 0 || !active()) {
                // 止めた後か、止めてすぐに始め直す前の求めの知らせ。
                return;
            }
            if (report.event == video::StreamEvent::kFailed) {
                finish(report.failure ? video_output_result_of(*report.failure)
                                      : VideoOutputResult::kConnectionLost);
                return;
            }
            // pa-video が自分で止めた（終了の途中など）。失敗ではないので結果は変えない。
            info_.state = VideoOutputState::kStopped;
            detail::bump_revision(info_.revision);
            publish();
            return;
        case video::StreamEvent::kTestSucceeded:
        case video::StreamEvent::kTestFailed:
            if (pending_tests_ == 0) {
                return;
            }
            --pending_tests_;
            if (pending_tests_ != 0 || info_.state != VideoOutputState::kTesting) {
                return;
            }
            if (report.event == video::StreamEvent::kTestFailed) {
                finish(report.failure ? video_output_result_of(*report.failure)
                                      : VideoOutputResult::kConnectFailed);
                return;
            }
            info_.state = VideoOutputState::kStopped;
            info_.last_result = VideoOutputResult::kOk;
            detail::bump_revision(info_.revision);
            publish();
            ui_.publish(cp::Notice{cp::NoticeSeverity::kInfo, "video_output_test_succeeded", {}});
            return;
    }
}

void VideoOutputDesk::on_process_state(cp::VideoProcessState state) {
    if (state == cp::VideoProcessState::kRunning) {
        process_running_ = true;
        return;
    }
    const bool was_running = std::exchange(process_running_, false);
    if (!was_running && state != cp::VideoProcessState::kFailed) {
        // 起動を待っている間（起動し直しを含む）は、送った求めを VideoProcessControl が覚えていて、
        // 接続したときに送る。
        return;
    }
    // 動いていたプロセスが止まったか、FAILED で覚えていた求めが捨てられた。送った求めの知らせは
    // もう届かない。
    pending_starts_ = 0;
    pending_tests_ = 0;
    if (info_.state != VideoOutputState::kStopped) {
        finish(VideoOutputResult::kProcessFailed);
    }
}

void VideoOutputDesk::publish() const {
    ui_.publish(cp::VideoOutputUpdated{info_});
}

bool VideoOutputDesk::start_process() {
    process_.ensure_started();
    // 自動の再起動の上限を超えて止めた（FAILED の）映像のプロセスは、オペレーターが起動し直すまで
    // 動かない。起動を求めても STOPPED のままなら、映像のプロセスを用意できていない（pa-engine が
    // パイプか共有メモリを作れなかった）。どちらも求めを送っても結果は届かない。
    const auto state = process_.state();
    return state != cp::VideoProcessState::kFailed && state != cp::VideoProcessState::kStopped;
}

std::optional<video::StreamTarget> VideoOutputDesk::target() const {
    if (!passphrase_) {
        return std::nullopt;
    }
    auto stream_target = settings_of(info_.config);
    stream_target.passphrase = *passphrase_;
    if (!video::is_valid_stream_target(stream_target)) {
        return std::nullopt;
    }
    return stream_target;
}

void VideoOutputDesk::finish(VideoOutputResult result) {
    info_.state = VideoOutputState::kStopped;
    info_.last_result = result;
    detail::bump_revision(info_.revision);
    publish();
    ui_.publish(cp::Notice{cp::NoticeSeverity::kWarning, notice_code_of(result), {}});
}

void VideoOutputDesk::wipe_passphrase() noexcept {
    if (passphrase_) {
        std::fill(passphrase_->begin(), passphrase_->end(), '\0');
        passphrase_.reset();
    }
}

}  // namespace vocroz::session
