// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_stream_thread.h の実装。

#include "win/win32_stream_thread.h"

#include <array>
#include <cstdint>

#include "video_constants.h"

namespace vocroz::pa_video::win {
namespace {

// SetWaitableTimer の相対時刻の単位（100 ns）。
constexpr std::int64_t kTimerUnitsPerMillisecond = 10'000;

// 高分解能のタイマー（Windows 10 1803 以降）。古い OS では通常のタイマーにする。
HANDLE create_timer() noexcept {
    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                            TIMER_ALL_ACCESS);
    if (timer == nullptr) {
        timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    return timer;
}

}  // namespace

std::unique_ptr<Win32StreamThread> Win32StreamThread::start(video::VideoStreamer& streamer) {
    HANDLE stop_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stop_event == nullptr) {
        return nullptr;
    }
    HANDLE timer = create_timer();
    if (timer == nullptr) {
        ::CloseHandle(stop_event);
        return nullptr;
    }
    return std::make_unique<Win32StreamThread>(streamer, stop_event, timer);
}

Win32StreamThread::Win32StreamThread(video::VideoStreamer& streamer, HANDLE stop_event,
                                     HANDLE timer)
    : streamer_(streamer), stop_event_(stop_event), timer_(timer), thread_([this] { run(); }) {}

Win32StreamThread::~Win32StreamThread() {
    ::SetEvent(stop_event_);
    if (thread_.joinable()) {
        thread_.join();
    }
    ::CloseHandle(timer_);
    ::CloseHandle(stop_event_);
}

void Win32StreamThread::run() {
    const std::array<HANDLE, 2> handles{stop_event_, timer_};
    LARGE_INTEGER due{};
    // 負の値は今からの相対時刻。
    due.QuadPart = -(kStreamIdleInterval.count() * kTimerUnitsPerMillisecond);
    while (true) {
        // 止める求めを見てから仕事をする（接続を待つ間に止められても、次の周期で抜ける）。
        if (::WaitForSingleObject(stop_event_, 0) == WAIT_OBJECT_0) {
            return;
        }
        while (streamer_.send_step()) {
            if (::WaitForSingleObject(stop_event_, 0) == WAIT_OBJECT_0) {
                return;
            }
        }
        if (!::SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
            if (::WaitForSingleObject(stop_event_,
                                      static_cast<DWORD>(kStreamIdleInterval.count())) ==
                WAIT_OBJECT_0) {
                return;
            }
            continue;
        }
        if (::WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE,
                                     INFINITE) == WAIT_OBJECT_0) {
            return;
        }
    }
}

}  // namespace vocroz::pa_video::win
