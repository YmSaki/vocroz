// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の VideoProcessControl。起動の依頼を数え、状態はテストが set_state() で決める。
// 実際のプロセスの起動と監視は pa-engine の VideoProcessSupervisor のテストで確かめる。
#pragma once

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
};

}  // namespace vocroz::session
