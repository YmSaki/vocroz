// SPDX-License-Identifier: AGPL-3.0-only
//
// 名前付きの共有メモリと合図の Win32 実装と、そのファクトリー関数。

#include "win/win32_shared_objects.h"

#include <cstdint>
#include <string>
#include <utility>

#include "vocroz/plugin_host/factories.h"

#include "detail/shared_object_name.h"

namespace vocroz::plugin_host {
namespace {

using common::make_unexpected;

// 名前は detail::is_valid_shared_object_name() で ASCII に限っているので、1 文字ずつ広げればよい。
[[nodiscard]] std::wstring local_name(std::string_view name) {
    std::wstring wide = L"Local\\vocroz-";
    for (const char c : name) {
        wide.push_back(static_cast<wchar_t>(c));
    }
    return wide;
}

[[nodiscard]] SharedObjectError error_of(DWORD error) noexcept {
    switch (error) {
        case ERROR_ALREADY_EXISTS:
            return SharedObjectError::kAlreadyExists;
        case ERROR_FILE_NOT_FOUND:
            return SharedObjectError::kNotFound;
        default:
            return SharedObjectError::kSystemError;
    }
}

}  // namespace

Win32SharedBlockMemory::Win32SharedBlockMemory(HANDLE mapping, std::span<std::byte> data) noexcept
    : mapping_(mapping), data_(data) {}

Win32SharedBlockMemory::~Win32SharedBlockMemory() {
    ::UnmapViewOfFile(data_.data());
    ::CloseHandle(mapping_);
}

std::span<std::byte> Win32SharedBlockMemory::bytes() const noexcept {
    return data_;
}

Win32BlockSignal::Win32BlockSignal(HANDLE event) noexcept : event_(event) {}

Win32BlockSignal::~Win32BlockSignal() {
    ::CloseHandle(event_);
}

void Win32BlockSignal::notify() noexcept VOCROZ_NONBLOCKING {
    // SetEvent は待たずに戻る。失敗しても、待つ側は制限時間で起きて番号を読み直す。
    (void)::SetEvent(event_);
}

bool Win32BlockSignal::wait_for(std::chrono::milliseconds timeout) noexcept {
    return ::WaitForSingleObject(event_, static_cast<DWORD>(timeout.count())) == WAIT_OBJECT_0;
}

common::Result<std::unique_ptr<SharedBlockMemory>, SharedObjectError> make_shared_block_memory(
    std::string_view name, std::size_t bytes, SharedObjectMode mode) {
    if (!detail::is_valid_shared_object_name(name) || bytes == 0) {
        return make_unexpected(SharedObjectError::kInvalidName);
    }
    const std::wstring wide = local_name(name);
    HANDLE mapping = nullptr;
    if (mode == SharedObjectMode::kCreate) {
        const auto size = static_cast<std::uint64_t>(bytes);
        mapping = ::CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                       static_cast<DWORD>(size >> 32U),
                                       static_cast<DWORD>(size & 0xFFFFFFFFU), wide.c_str());
        if (mapping != nullptr && ::GetLastError() == ERROR_ALREADY_EXISTS) {
            ::CloseHandle(mapping);
            return make_unexpected(SharedObjectError::kAlreadyExists);
        }
    } else {
        mapping = ::OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, wide.c_str());
    }
    if (mapping == nullptr) {
        return make_unexpected(error_of(::GetLastError()));
    }
    void* data = ::MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, bytes);
    if (data == nullptr) {
        ::CloseHandle(mapping);
        return make_unexpected(SharedObjectError::kSystemError);
    }
    return std::unique_ptr<SharedBlockMemory>(std::make_unique<Win32SharedBlockMemory>(
        mapping, std::span(static_cast<std::byte*>(data), bytes)));
}

common::Result<std::unique_ptr<BlockSignal>, SharedObjectError> make_block_signal(
    std::string_view name, SharedObjectMode mode) {
    if (!detail::is_valid_shared_object_name(name)) {
        return make_unexpected(SharedObjectError::kInvalidName);
    }
    const std::wstring wide = local_name(name);
    HANDLE event = nullptr;
    if (mode == SharedObjectMode::kCreate) {
        // 自動リセット: 待つ側が 1 回起きるたびに戻る。溜まった合図はまとめて 1 回になる。
        event = ::CreateEventW(nullptr, FALSE, FALSE, wide.c_str());
        if (event != nullptr && ::GetLastError() == ERROR_ALREADY_EXISTS) {
            ::CloseHandle(event);
            return make_unexpected(SharedObjectError::kAlreadyExists);
        }
    } else {
        event = ::OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, wide.c_str());
    }
    if (event == nullptr) {
        return make_unexpected(error_of(::GetLastError()));
    }
    return std::unique_ptr<BlockSignal>(std::make_unique<Win32BlockSignal>(event));
}

}  // namespace vocroz::plugin_host
