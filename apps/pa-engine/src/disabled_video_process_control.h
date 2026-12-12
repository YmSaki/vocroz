// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のプロセスを用意できなかったとき（パイプや共有メモリを作れない）に session へ渡す
// VideoProcessControl。起動の依頼を受けても何もせず、状態は STOPPED のまま。
// 映像が使えなくても音声の処理は続けるため、session に null を渡さずにこれで埋める。
#pragma once

#include <string>

#include "vocroz/common/result.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/session/ports/video_process_control.h"

namespace vocroz::engine {

/// 何もしない VideoProcessControl。
/// スレッド安全性: コントロールスレッドから呼ぶ。
class DisabledVideoProcessControl final : public session::VideoProcessControl {
public:
    void ensure_started() override {}
    void restart() override {}
    [[nodiscard]] control_protocol::VideoProcessState state() const override {
        return control_protocol::VideoProcessState::kStopped;
    }
    void update_state(const video::VideoProgramState& /*state*/) override {}
    void set_preview_enabled(bool /*enabled*/) override {}
    /// 映像のプロセスがないので録画できない。
    [[nodiscard]] common::Result<session::VideoRecordingTarget,
                                 control_protocol::VideoRecorderResult>
    start_recording(const std::string& /*media_folder*/) override {
        return common::make_unexpected(control_protocol::VideoRecorderResult::kProcessFailed);
    }
    void stop_recording() override {}
    void recover_recording(const std::string& /*path*/) override {}
    // 映像のプロセスがないので外部出力もできない。session は起動を求めても STOPPED のままなのを見て
    // 求めを送らない。
    void start_stream(const video::StreamTarget& /*target*/) override {}
    void stop_stream() override {}
    void test_stream(const video::StreamTarget& /*target*/) override {}
};

}  // namespace vocroz::engine
