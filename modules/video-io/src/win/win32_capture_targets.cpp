// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_capture_targets.h の実装。

#include "win/win32_capture_targets.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <utility>

#include <dwmapi.h>
#include <winrt/base.h>

#include "vocroz/video/constants.h"

#include "video_io_constants.h"

namespace vocroz::video_io {
namespace {

/// QueryFullProcessImageNameW に渡すバッファの長さ。長いパス（\\?\ の形）も入る長さ。
constexpr DWORD kMaxImagePath = 32768;

std::string to_utf8(std::wstring_view text) {
    return winrt::to_string(text);
}

std::wstring to_wide(std::string_view text) {
    return std::wstring(winrt::to_hstring(text));
}

bool equals_ignore_case(std::wstring_view a, std::wstring_view b) {
    return ::CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                  static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

// 実行ファイル名（パスを除く）。管理者で動くプロセスなど、開けなければ空。
std::wstring executable_of(DWORD process_id) {
    const winrt::handle process{
        ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process_id)};
    if (!process) {
        return {};
    }
    std::wstring path(kMaxImagePath, L'\0');
    DWORD length = kMaxImagePath;
    if (!::QueryFullProcessImageNameW(process.get(), 0, path.data(), &length)) {
        return {};
    }
    path.resize(length);
    return std::filesystem::path(path).filename().wstring();
}

bool is_cloaked(HWND window) {
    DWORD cloaked = 0;
    return SUCCEEDED(::DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
           cloaked != 0;
}

std::wstring title_of(HWND window) {
    const int length = ::GetWindowTextLengthW(window);
    if (length <= 0) {
        return {};
    }
    std::wstring title(static_cast<std::size_t>(length) + 1, L'\0');
    const int copied = ::GetWindowTextW(window, title.data(), length + 1);
    title.resize(static_cast<std::size_t>(std::max(copied, 0)));
    return title;
}

video::Size size_of(const RECT& rect) {
    return video::Size{static_cast<std::uint32_t>(std::max(0L, rect.right - rect.left)),
                       static_cast<std::uint32_t>(std::max(0L, rect.bottom - rect.top))};
}

video::Size window_size(HWND window) {
    // DWM の枠（影を除く）が、Windows Graphics Capture が取り込む範囲に近い。
    RECT rect{};
    if (FAILED(::DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &rect, sizeof(rect))) &&
        !::GetWindowRect(window, &rect)) {
        return {};
    }
    return size_of(rect);
}

// 列挙の規則（表示中、クロークされていない、タイトルがある、実行ファイル名が分かる）に合えば
// 対象を返す。
std::optional<WindowTarget> to_target(HWND window) {
    if (!::IsWindowVisible(window) || is_cloaked(window)) {
        return std::nullopt;
    }
    const std::wstring title = title_of(window);
    if (title.empty()) {
        return std::nullopt;
    }
    DWORD process_id = 0;
    ::GetWindowThreadProcessId(window, &process_id);
    const std::wstring executable = executable_of(process_id);
    if (executable.empty()) {
        return std::nullopt;
    }
    WindowTarget target{window, process_id, to_utf8(executable), to_utf8(title),
                        window_size(window)};
    // 識別子として保存できない長さなら、次の起動で探せないので載せない。
    if (target.title.size() > video::kMaxCaptureIdentifierBytes ||
        target.executable.size() > video::kMaxCaptureIdentifierBytes) {
        return std::nullopt;
    }
    return target;
}

BOOL CALLBACK collect_window(HWND window, LPARAM context) {
    auto& targets = *reinterpret_cast<std::vector<WindowTarget>*>(context);
    if (auto target = to_target(window)) {
        targets.push_back(std::move(*target));
    }
    return TRUE;
}

BOOL CALLBACK collect_display(HMONITOR monitor, HDC /*dc*/, LPRECT /*rect*/, LPARAM context) {
    auto& targets = *reinterpret_cast<std::vector<DisplayTarget>*>(context);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!::GetMonitorInfoW(monitor, &info)) {
        return TRUE;
    }
    // 解像度は表示設定から取る。モニターの矩形は DPI の仮想化で小さく見えることがあるため。
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    video::Size size = size_of(info.rcMonitor);
    if (::EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode)) {
        size = video::Size{mode.dmPelsWidth, mode.dmPelsHeight};
    }
    targets.push_back(DisplayTarget{monitor, to_utf8(info.szDevice), size});
    return TRUE;
}

}  // namespace

std::vector<WindowTarget> enumerate_windows() {
    std::vector<WindowTarget> targets;
    ::EnumWindows(collect_window, reinterpret_cast<LPARAM>(&targets));
    return targets;
}

bool is_own_window(const WindowTarget& target) {
    if (target.process_id == ::GetCurrentProcessId()) {
        return true;
    }
    const std::wstring executable = to_wide(target.executable);
    return std::ranges::any_of(kOwnExecutables, [&](std::wstring_view own) {
        return equals_ignore_case(executable, own);
    });
}

std::vector<DisplayTarget> enumerate_displays() {
    std::vector<DisplayTarget> targets;
    ::EnumDisplayMonitors(nullptr, nullptr, collect_display, reinterpret_cast<LPARAM>(&targets));
    return targets;
}

std::optional<HWND> find_window(std::string_view executable, std::string_view title) {
    const std::wstring wide_executable = to_wide(executable);
    for (const auto& target : enumerate_windows()) {
        if (target.title == title &&
            equals_ignore_case(to_wide(target.executable), wide_executable)) {
            return target.window;
        }
    }
    return std::nullopt;
}

std::optional<HMONITOR> find_display(std::string_view device) {
    for (const auto& target : enumerate_displays()) {
        if (target.device == device) {
            return target.monitor;
        }
    }
    return std::nullopt;
}

}  // namespace vocroz::video_io
