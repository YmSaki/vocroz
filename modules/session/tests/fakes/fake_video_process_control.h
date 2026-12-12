// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の VideoProcessControl。起動の依頼を数え、状態はテストが set_state() で決める。
// 実際のプロセスの起動と監視は pa-engine の VideoProcessSupervisor のテストで確かめる。
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "vocroz/control_protocol/states.h"
#include "vocroz/session/ports/video_process_control.h"

namespace vocroz::session {

/// 依頼を数える VideoProcessControl。
class FakeVideoProcessControl final : public VideoProcessControl {
public:
    void ensure_started() override {
        ++starts_;
    }

    void restart() override {
        ++restarts_;
    }

    [[nodiscard]] control_protocol::VideoProcessState state() const override {
        return state_;
    }

    void update_state(const video::VideoProgramState& state) override {
        last_state = state;
        ++state_updates;
    }

    void set_preview_enabled(bool enabled) override {
        preview_enabled = enabled;
    }

    [[nodiscard]] common::Result<VideoRecordingTarget, control_protocol::VideoRecorderResult>
    start_recording(const std::string& media_folder) override {
        recording_folders.push_back(media_folder);
        if (recording_error) {
            return common::make_unexpected(*recording_error);
        }
        ++take_number_;
        const std::string take = "20261212-10150" + std::to_string(take_number_);
        return VideoRecordingTarget{take, media_folder + "/" + take + "/01-Program.mp4"};
    }

    void stop_recording() override {
        ++recording_stops;
    }

    void recover_recording(const std::string& path) override {
        recoveries.push_back(path);
    }

    void start_stream(const video::StreamTarget& target) override {
        stream_requests.push_back(StreamRequest::kStart);
        last_stream_target = target;
    }

    void stop_stream() override {
        stream_requests.push_back(StreamRequest::kStop);
    }

    void test_stream(const video::StreamTarget& target) override {
        stream_requests.push_back(StreamRequest::kTest);
        last_stream_target = target;
    }

    /// 外部出力の求めの種類。
    enum class StreamRequest { kStart, kStop, kTest };
    /// 外部出力の求め（順に）。
    std::vector<StreamRequest> stream_requests;
    /// 最後の start_stream() か test_stream() の宛先。
    std::optional<video::StreamTarget> last_stream_target;

    /// start_recording() に渡されたメディアフォルダ（順に）。
    std::vector<std::string> recording_folders;
    /// start_recording() が返す失敗。std::nullopt なら成功する。
    std::optional<control_protocol::VideoRecorderResult> recording_error;
    /// stop_recording() を呼んだ回数。
    int recording_stops = 0;
    /// recover_recording() に渡されたパス（順に）。
    std::vector<std::string> recoveries;

    /// 最後に伝えられた番組の状態。
    std::optional<video::VideoProgramState> last_state;
    /// update_state() を呼んだ回数。
    int state_updates = 0;
    /// 最後に伝えられたプレビューの購読。
    bool preview_enabled = false;

    /// state() が返す状態を決める。
    void set_state(control_protocol::VideoProcessState state) noexcept {
        state_ = state;
    }

    /// @return ensure_started() を呼んだ回数
    [[nodiscard]] int starts() const noexcept {
        return starts_;
    }

    /// @return restart() を呼んだ回数
    [[nodiscard]] int restarts() const noexcept {
        return restarts_;
    }

private:
    control_protocol::VideoProcessState state_ = control_protocol::VideoProcessState::kStopped;
    int starts_ = 0;
    int restarts_ = 0;
    int take_number_ = 0;
};

}  // namespace vocroz::session
