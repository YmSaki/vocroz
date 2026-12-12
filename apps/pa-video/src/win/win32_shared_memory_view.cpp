// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_shared_memory_view.h の実装。

#include "win/win32_shared_memory_view.h"

#include <windows.h>

namespace vocroz::pa_video::win {

std::unique_ptr<Win32SharedMemoryView> Win32SharedMemoryView::open(std::uintptr_t value) {
    HANDLE handle = reinterpret_cast<HANDLE>(value);
    // 大きさ 0 はマッピング全体をマップする。ハンドルがファイルマッピングでなければ失敗する。
    void* view = ::MapViewOfFile(handle, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0);
    if (view == nullptr) {
        return nullptr;
    }
    // マップした範囲の大きさは、ページ単位に切り上げた値になる。AudioFeedRing::attach() は
    // ヘッダーに書かれた大きさと比べるので、切り上げの分は使わない。
    MEMORY_BASIC_INFORMATION info{};
    if (::VirtualQuery(view, &info, sizeof(info)) == 0) {
        ::UnmapViewOfFile(view);
        return nullptr;
    }
    return std::unique_ptr<Win32SharedMemoryView>(
        new Win32SharedMemoryView(handle, static_cast<std::byte*>(view), info.RegionSize));
}

Win32SharedMemoryView::~Win32SharedMemoryView() {
    ::UnmapViewOfFile(view_);
    ::CloseHandle(static_cast<HANDLE>(handle_));
}

}  // namespace vocroz::pa_video::win
