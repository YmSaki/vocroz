// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video の合成スレッド（AGENTS.md 2.3、docs/adr/0046-video-architecture.md）。
// VideoPipeline::compose_tick() を出力のフレームの間隔ごとに呼ぶ。間隔の待ちは高分解能の
// 待機可能タイマーで行う（既定のタイマーの分解能 15.6 ms では 30 fps の周期を守れないため）。
// 待つのはタイマーと止める知らせだけで、ほかのスレッドのロックや待ち行列は待たない。
#pragma once

#include <cstdint>
#include <memory>
#include <thread>

#include <windows.h>

#include "vocroz/video/video_pipeline.h"

namespace vocroz::pa_video::win {

/// 合成スレッド。
/// スレッド安全性: 作成と破棄はコントロールスレッドで行う。破棄はスレッドを止めて合流する。
class Win32ComposeThread {
public:
    /// スレッドを始める。
    /// @param pipeline 合成するパイプライン。このオブジェクトより長く生存させる
    /// @return スレッド。イベントかタイマーを作れなければ nullptr
    [[nodiscard]] static std::unique_ptr<Win32ComposeThread> start(video::VideoPipeline& pipeline);

    Win32ComposeThread(video::VideoPipeline& pipeline, HANDLE stop_event, HANDLE timer);
    Win32ComposeThread(const Win32ComposeThread&) = delete;
    Win32ComposeThread& operator=(const Win32ComposeThread&) = delete;
    ~Win32ComposeThread();

private:
    void run();
    /// 今の QPC。
    [[nodiscard]] static std::int64_t now_qpc() noexcept;

    video::VideoPipeline& pipeline_;
    HANDLE stop_event_;
    HANDLE timer_;
    std::thread thread_;
};

/// QPC の周波数（1 秒の値）。
[[nodiscard]] std::int64_t qpc_frequency() noexcept;

}  // namespace vocroz::pa_video::win
