// SPDX-License-Identifier: AGPL-3.0-only
//
// 取り込みの対象（トップレベルのウィンドウとモニター）を Win32 で列挙し、保存した識別子
// （実行ファイル名とタイトル、モニターのデバイス名）から探す。
// 一覧（WgcCaptureTargetCatalog）と取り込み（WgcFrameSource）が同じ規則で対象を見るので、
// 規則をここに 1 つだけ置く。
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <windows.h>

#include "vocroz/video/geometry.h"

namespace vocroz::video_io {

/// 取り込めるトップレベルのウィンドウ 1 つ。
struct WindowTarget {
    HWND window = nullptr;
    DWORD process_id = 0;
    /// 実行ファイル名（パスを除く。UTF-8）。
    std::string executable;
    /// タイトル（UTF-8）。
    std::string title;
    /// 画面上の大きさ（DWM の枠を含む画素）。
    video::Size size;
};

/// モニター 1 つ。
struct DisplayTarget {
    HMONITOR monitor = nullptr;
    /// デバイス名（例: "\\.\DISPLAY1"。UTF-8）。
    std::string device;
    /// 今の解像度（画素）。
    video::Size size;
};

/// 表示中で、クロークされておらず、タイトルがあり、実行ファイル名が分かるトップレベルのウィンドウを、
/// 前面から順に返す。識別子として保存できない長さのタイトルの窓は除く。
/// スレッド安全性: どのスレッドからも呼べる。
[[nodiscard]] std::vector<WindowTarget> enumerate_windows();

/// VOCROZ 自身の窓（このプロセスか、VOCROZ の実行ファイルの窓）か。
[[nodiscard]] bool is_own_window(const WindowTarget& target);

/// モニターを列挙する。
/// スレッド安全性: どのスレッドからも呼べる。
[[nodiscard]] std::vector<DisplayTarget> enumerate_displays();

/// 実行ファイル名（大文字と小文字を区別しない）とタイトル（完全一致）が一致する、最も前面の
/// ウィンドウを探す。このプロセスの窓も対象にする（一覧から除くのは利用者に見せないためで、
/// 指定された窓を取り込めなくするためではない）。
/// @return 見つからなければ std::nullopt
[[nodiscard]] std::optional<HWND> find_window(std::string_view executable, std::string_view title);

/// デバイス名が一致するモニターを探す。
/// @return 見つからなければ std::nullopt
[[nodiscard]] std::optional<HMONITOR> find_display(std::string_view device);

}  // namespace vocroz::video_io
