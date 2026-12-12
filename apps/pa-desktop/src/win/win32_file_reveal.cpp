// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_file_reveal.h の実装。

#include "win/win32_file_reveal.h"

#include <string>
#include <vector>

#include <windows.h>

namespace vocroz::pa_desktop::win {

bool reveal_in_explorer(const std::filesystem::path& file) {
    // PATH の検索に頼らず、Windows のフォルダの explorer.exe を起動する
    // （同じ名前の別の実行ファイルを拾わないため）。
    wchar_t windows_dir[MAX_PATH] = {};
    const UINT length = GetWindowsDirectoryW(windows_dir, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return false;
    }
    const std::wstring explorer = std::wstring{windows_dir, length} + L"\\explorer.exe";
    // Windows のパスは引用符を含められないので、引用符で囲むだけで 1 つの引数になる。
    std::wstring command_line = L"\"" + explorer + L"\" /select,\"" + file.wstring() + L"\"";
    std::vector<wchar_t> buffer(command_line.begin(), command_line.end());
    buffer.push_back(L'\0');
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(explorer.c_str(), buffer.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       nullptr, &startup, &process) == 0) {
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

}  // namespace vocroz::pa_desktop::win
