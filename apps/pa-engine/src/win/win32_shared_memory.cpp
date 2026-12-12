// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_shared_memory.h の実装。

#include "win/win32_shared_memory.h"

#include <windows.h>

namespace vocroz::engine::win {

std::shared_ptr<Win32SharedMemory> Win32SharedMemory::create(std::size_t bytes) {
    const auto size = static_cast<std::uint64_t>(bytes);
    HANDLE mapping =
        ::CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                             static_cast<DWORD>(size >> 32U), static_cast<DWORD>(size), nullptr);
    if (mapping == nullptr) {
        return nullptr;
    }
    void* view = ::MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, bytes);
    if (view == nullptr) {
        ::CloseHandle(mapping);
        return nullptr;
    }
    return std::shared_ptr<Win32SharedMemory>(
        new Win32SharedMemory(mapping, static_cast<std::byte*>(view), bytes));
}

Win32SharedMemory::~Win32SharedMemory() {
    ::UnmapViewOfFile(view_);
    ::CloseHandle(static_cast<HANDLE>(mapping_));
}

}  // namespace vocroz::engine::win
