// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_compose_thread.h の実装。

#include "win/win32_compose_thread.h"

#include <algorithm>
#include <array>

#include "vocroz/win32_support/com_utils.h"

namespace vocroz::pa_video::win {
namespace {

// SetWaitableTimer の相対時刻の単位（100 ns）の 1 秒の値。
constexpr std::int64_t kTimerUnitsPerSecond = 10'000'000;

// 高分解能のタイマー（Windows 10 1803 以降）。古い OS では通常のタイマーにする（周期の揺れは
// 大きくなるが、遅れた周期は FrameDropPolicy が飛ばす）。
HANDLE create_timer() noexcept {
    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                            TIMER_ALL_ACCESS);
    if (timer == nullptr) {
        timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    return timer;
}

}  // namespace

std::int64_t qpc_frequency() noexcept {
    LARGE_INTEGER frequency{};
    ::QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart;
}

std::unique_ptr<Win32ComposeThread> Win32ComposeThread::start(video::VideoPipeline& pipeline) {
    HANDLE stop_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stop_event == nullptr) {
        return nullptr;
    }
    HANDLE timer = create_timer();
    if (timer == nullptr) {
        ::CloseHandle(stop_event);
        return nullptr;
    }
    return std::make_unique<Win32ComposeThread>(pipeline, stop_event, timer);
}

Win32ComposeThread::Win32ComposeThread(video::VideoPipeline& pipeline, HANDLE stop_event,
                                       HANDLE timer)
    : pipeline_(pipeline), stop_event_(stop_event), timer_(timer), thread_([this] { run(); }) {}

Win32ComposeThread::~Win32ComposeThread() {
    ::SetEvent(stop_event_);
    if (thread_.joinable()) {
        thread_.join();
    }
    ::CloseHandle(timer_);
    ::CloseHandle(stop_event_);
}

std::int64_t Win32ComposeThread::now_qpc() noexcept {
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    return now.QuadPart;
}

void Win32ComposeThread::run() {
    // プレビューの JPEG（WIC）の作成に COM が要る。
    const win32_support::ComApartment com;
    const std::int64_t frequency = qpc_frequency();
    const std::array<HANDLE, 2> handles{stop_event_, timer_};
    while (true) {
        const std::int64_t next = pipeline_.compose_tick(now_qpc());
        const std::int64_t wait = std::max<std::int64_t>(0, next - now_qpc());
        // 負の値は今からの相対時刻。
        LARGE_INTEGER due{};
        due.QuadPart = -(wait * kTimerUnitsPerSecond / frequency);
        if (!::SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
            // タイマーを使えなければ、止める知らせを待つ間に周期をおく（Sleep と同じ）。
            if (::WaitForSingleObject(stop_event_, static_cast<DWORD>(wait * 1000 / frequency)) ==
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
