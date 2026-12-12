// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_recorder_threads.h の実装。

#include "win/win32_recorder_threads.h"

#include <array>
#include <chrono>

#include "vocroz/win32_support/com_utils.h"

#include "video_constants.h"

namespace vocroz::pa_video::win {
namespace {

// SetWaitableTimer の相対時刻の単位（100 ns）。
constexpr std::int64_t kTimerUnitsPerMillisecond = 10'000;

// 高分解能のタイマー（Windows 10 1803 以降）。古い OS では通常のタイマーにする（周期が 15.6 ms に
// なるが、60 fps でも待ち行列の 2 フレームに収まる）。
HANDLE create_timer() noexcept {
    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                            TIMER_ALL_ACCESS);
    if (timer == nullptr) {
        timer = ::CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }
    return timer;
}

std::int64_t now_qpc() noexcept {
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    return now.QuadPart;
}

}  // namespace

std::unique_ptr<Win32RecorderThreads> Win32RecorderThreads::start(video::VideoRecorder& recorder) {
    HANDLE stop_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (stop_event == nullptr) {
        return nullptr;
    }
    HANDLE timer = create_timer();
    if (timer == nullptr) {
        ::CloseHandle(stop_event);
        return nullptr;
    }
    return std::make_unique<Win32RecorderThreads>(recorder, stop_event, timer);
}

Win32RecorderThreads::Win32RecorderThreads(video::VideoRecorder& recorder, HANDLE stop_event,
                                           HANDLE timer)
    : recorder_(recorder),
      stop_event_(stop_event),
      timer_(timer),
      encode_thread_([this] { run_encode(); }),
      writer_thread_([this] { run_writer(); }) {}

Win32RecorderThreads::~Win32RecorderThreads() {
    ::SetEvent(stop_event_);
    if (encode_thread_.joinable()) {
        encode_thread_.join();
    }
    if (writer_thread_.joinable()) {
        writer_thread_.join();
    }
    ::CloseHandle(timer_);
    ::CloseHandle(stop_event_);
}

void Win32RecorderThreads::run_encode() {
    // Media Foundation のエンコーダーの生成と利用に COM が要る。初期化できなければエンコーダーを
    // 作れず、録画の開始が失敗として知らされる（リングは読み続ける）。
    const win32_support::ComApartment com;
    const std::array<HANDLE, 2> handles{stop_event_, timer_};
    LARGE_INTEGER due{};
    // 負の値は今からの相対時刻。
    due.QuadPart = -(kEncodeTickInterval.count() * kTimerUnitsPerMillisecond);
    while (true) {
        recorder_.encode_step(now_qpc());
        if (!::SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
            if (::WaitForSingleObject(stop_event_,
                                      static_cast<DWORD>(kEncodeTickInterval.count())) ==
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

void Win32RecorderThreads::run_writer() {
    while (true) {
        while (recorder_.write_step()) {
        }
        if (::WaitForSingleObject(stop_event_, static_cast<DWORD>(kWriterIdleInterval.count())) ==
            WAIT_OBJECT_0) {
            return;
        }
    }
}

}  // namespace vocroz::pa_video::win
