// SPDX-License-Identifier: AGPL-3.0-only
//
// install_dir_process_stopper.h の実装。

#include "win/install_dir_process_stopper.h"

// clang-format off
#include <windows.h>
#include <tlhelp32.h>
// clang-format on

#include <string>
#include <vector>

namespace vocroz::updater::win {
namespace {

// 強制終了したプロセスの終了コード。pa-engine の監視などが通常の終了と区別できるように 1 にする。
constexpr UINT kTerminatedExitCode = 1;

// 1 つのプロセスの終了を待つ上限。強制終了は通常すぐに終わり、ハンドルが閉じられてから
// MSI がファイルを削除できるようになるので、待ちすぎずにアンインストールを続ける。
constexpr DWORD kWaitPerProcessMilliseconds = 5000;

class Handle {
public:
    explicit Handle(HANDLE handle) noexcept : handle_(handle) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }
    Handle& operator=(Handle&&) = delete;
    ~Handle() {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
        }
    }

    [[nodiscard]] HANDLE get() const noexcept {
        return handle_;
    }
    [[nodiscard]] bool valid() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

private:
    HANDLE handle_;
};

[[nodiscard]] std::wstring image_path_of(HANDLE process) {
    std::vector<wchar_t> buffer(MAX_PATH);
    while (true) {
        auto length = static_cast<DWORD>(buffer.size());
        if (::QueryFullProcessImageNameW(process, 0, buffer.data(), &length)) {
            return std::wstring{buffer.data(), length};
        }
        if (::GetLastError() != ERROR_INSUFFICIENT_BUFFER || buffer.size() >= 32768) {
            return {};
        }
        buffer.resize(buffer.size() * 2);
    }
}

// Windows のパスは大文字と小文字を区別しないので、序数の比較で大文字と小文字を無視して比べる。
[[nodiscard]] bool starts_with_folder(const std::wstring& path, const std::wstring& prefix) {
    if (prefix.empty() || path.size() <= prefix.size()) {
        return false;
    }
    return ::CompareStringOrdinal(path.c_str(), static_cast<int>(prefix.size()), prefix.c_str(),
                                  static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL;
}

}  // namespace

std::size_t stop_processes_under(const std::filesystem::path& folder) {
    // 末尾に区切りを付け、"VOCROZ2" のような名前の似た別のフォルダに一致しないようにする。
    std::wstring prefix = folder.wstring();
    if (!prefix.empty() && prefix.back() != L'\\') {
        prefix.push_back(L'\\');
    }

    const Handle snapshot{::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    if (!snapshot.valid()) {
        return 1;
    }
    std::vector<Handle> terminated;
    std::size_t failures = 0;
    const DWORD self = ::GetCurrentProcessId();
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = ::Process32FirstW(snapshot.get(), &entry); more;
         more = ::Process32NextW(snapshot.get(), &entry)) {
        if (entry.th32ProcessID == self || entry.th32ProcessID == 0) {
            continue;
        }
        Handle process{
            ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE,
                          FALSE, entry.th32ProcessID)};
        // 開けないプロセスは別のユーザーかシステムのもので、ユーザー単位のインストール先からは
        // 起動していないので、数えずに飛ばす。
        if (!process.valid() || !starts_with_folder(image_path_of(process.get()), prefix)) {
            continue;
        }
        if (::TerminateProcess(process.get(), kTerminatedExitCode)) {
            terminated.push_back(std::move(process));
        } else {
            ++failures;
        }
    }
    for (const auto& process : terminated) {
        if (::WaitForSingleObject(process.get(), kWaitPerProcessMilliseconds) != WAIT_OBJECT_0) {
            ++failures;
        }
    }
    return failures;
}

}  // namespace vocroz::updater::win
