// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用: 1 色で塗ったトップレベルのウィンドウを、専用のスレッドのメッセージループで出す。
// ウィンドウのキャプチャと一覧を、ほかのアプリに頼らずに確かめるため。
#pragma once

#include <future>
#include <string>
#include <thread>
#include <utility>

#include <windows.h>

namespace vocroz::video_io::test {

/// 表示中のウィンドウ 1 つ。破棄すると閉じる。
class TestWindow {
public:
    /// @param title ウィンドウのタイトル（ほかの窓と重ならない値にする）
    /// @param color 塗る色
    TestWindow(std::wstring title, COLORREF color) : title_(std::move(title)), color_(color) {
        std::promise<HWND> created;
        auto future = created.get_future();
        thread_ = std::thread([this, &created] { run(created); });
        window_ = future.get();
    }

    ~TestWindow() {
        close();
    }

    TestWindow(const TestWindow&) = delete;
    TestWindow& operator=(const TestWindow&) = delete;

    /// ウィンドウ。作れなければ nullptr。
    [[nodiscard]] HWND handle() const noexcept {
        return window_;
    }

    /// ウィンドウを閉じ、メッセージループのスレッドの終わりを待つ。
    void close() {
        if (window_ != nullptr) {
            ::PostMessageW(window_, WM_CLOSE, 0, 0);
            window_ = nullptr;
        }
        if (thread_.joinable()) {
            thread_.join();
        }
    }

private:
    static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_DESTROY) {
            ::PostQuitMessage(0);
            return 0;
        }
        return ::DefWindowProcW(window, message, w, l);
    }

    void run(std::promise<HWND>& created) {
        const HBRUSH brush = ::CreateSolidBrush(color_);
        const std::wstring class_name = L"VocrozVideoIoTest-" + title_;
        WNDCLASSW window_class{};
        window_class.lpfnWndProc = window_proc;
        window_class.hInstance = ::GetModuleHandleW(nullptr);
        window_class.hbrBackground = brush;
        window_class.lpszClassName = class_name.c_str();
        ::RegisterClassW(&window_class);
        const HWND window = ::CreateWindowExW(0, class_name.c_str(), title_.c_str(),
                                              WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, 320, 240,
                                              nullptr, nullptr, window_class.hInstance, nullptr);
        if (window != nullptr) {
            ::ShowWindow(window, SW_SHOWNORMAL);
            ::UpdateWindow(window);
        }
        created.set_value(window);
        if (window != nullptr) {
            MSG message{};
            while (::GetMessageW(&message, nullptr, 0, 0) > 0) {
                ::TranslateMessage(&message);
                ::DispatchMessageW(&message);
            }
        }
        ::UnregisterClassW(class_name.c_str(), window_class.hInstance);
        ::DeleteObject(brush);
    }

    std::wstring title_;
    COLORREF color_;
    HWND window_ = nullptr;
    std::thread thread_;
};

}  // namespace vocroz::video_io::test
