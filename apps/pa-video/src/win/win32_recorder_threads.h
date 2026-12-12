// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video のエンコードスレッドと録画の書き出しスレッド（AGENTS.md 2.3、
// docs/adr/0046-video-architecture.md）。
// - エンコードスレッド: kEncodeTickInterval ごとに VideoRecorder::encode_step() を呼ぶ。録画して
//   いない間も、録画と外部出力の音声のリングを読んで空ける。Media Foundation のエンコーダーを作り、
//   使うので、COM を MTA で初期化する。間隔の待ちは高分解能の待機可能タイマーで行う
// - 録画の書き出しスレッド: 仕事がある間 VideoRecorder::write_step() を呼び続け、なくなったら
//   kWriterIdleInterval だけ待つ。ディスクの遅れでエンコードスレッドを待たせないために分ける
#pragma once

#include <cstdint>
#include <memory>
#include <thread>

#include <windows.h>

#include "vocroz/video/video_recorder.h"

namespace vocroz::pa_video::win {

/// エンコードスレッドと録画の書き出しスレッド。
/// スレッド安全性: 作成と破棄はコントロールスレッドで行う。破棄は 2 つのスレッドを止めて合流する。
class Win32RecorderThreads {
public:
    /// スレッドを始める。
    /// @param recorder 録画。このオブジェクトより長く生存させる
    /// @return スレッド。イベントかタイマーを作れなければ nullptr
    [[nodiscard]] static std::unique_ptr<Win32RecorderThreads> start(
        video::VideoRecorder& recorder);

    Win32RecorderThreads(video::VideoRecorder& recorder, HANDLE stop_event, HANDLE timer);
    Win32RecorderThreads(const Win32RecorderThreads&) = delete;
    Win32RecorderThreads& operator=(const Win32RecorderThreads&) = delete;
    ~Win32RecorderThreads();

private:
    void run_encode();
    void run_writer();

    video::VideoRecorder& recorder_;
    HANDLE stop_event_;
    HANDLE timer_;
    std::thread encode_thread_;
    std::thread writer_thread_;
};

}  // namespace vocroz::pa_video::win
