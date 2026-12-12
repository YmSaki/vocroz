// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video の外部出力の送信スレッド（AGENTS.md 2.3、docs/adr/0046-video-architecture.md）。
// 仕事がある間 VideoStreamer::send_step() を呼び続け、なくなったら kStreamIdleInterval だけ待つ。
// SRT の接続を待つ間（数秒）や送信の遅れで、エンコードスレッドと録画の書き出しスレッドを待たせない
// ために分ける。間隔の待ちは高分解能の待機可能タイマーで行う（既定のタイマーの分解能 15.6 ms で
// 待つと、送り出しがフレームの間隔より遅れるため）。
#pragma once

#include <memory>
#include <thread>

#include <windows.h>

#include "vocroz/video/video_streamer.h"

namespace vocroz::pa_video::win {

/// 外部出力の送信スレッド。
/// スレッド安全性: 作成と破棄はコントロールスレッドで行う。破棄はスレッドを止めて合流する。
class Win32StreamThread {
public:
    /// スレッドを始める。
    /// @param streamer 外部出力。このオブジェクトより長く生存させる
    /// @return スレッド。イベントかタイマーを作れなければ nullptr
    [[nodiscard]] static std::unique_ptr<Win32StreamThread> start(video::VideoStreamer& streamer);

    Win32StreamThread(video::VideoStreamer& streamer, HANDLE stop_event, HANDLE timer);
    Win32StreamThread(const Win32StreamThread&) = delete;
    Win32StreamThread& operator=(const Win32StreamThread&) = delete;
    ~Win32StreamThread();

private:
    void run();

    video::VideoStreamer& streamer_;
    HANDLE stop_event_;
    HANDLE timer_;
    std::thread thread_;
};

}  // namespace vocroz::pa_video::win
