// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のプロセスを用意できなかったとき（パイプや共有メモリを作れない）に session へ渡す
// VideoProcessControl。起動の依頼を受けても何もせず、状態は STOPPED のまま。
// 映像が使えなくても音声の処理は続けるため、session に null を渡さずにこれで埋める。
#pragma once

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
};

}  // namespace vocroz::engine
