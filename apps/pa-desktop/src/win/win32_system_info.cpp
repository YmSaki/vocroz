// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_system_info.h の実装。

#include "win/win32_system_info.h"

#include <cstdint>

#include <windows.h>

namespace vocroz::pa_desktop::win {
namespace {

// GetVersionExW はマニフェストに書いた版までしか返さないので、実際の版を返す RtlGetVersion を使う。
using RtlGetVersionFunction = LONG(WINAPI*)(OSVERSIONINFOW*);

[[nodiscard]] std::string os_line() {
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll == nullptr) {
        return "OS: 不明";
    }
    // GetProcAddress の戻り値は関数の型を持たないので、名前付きのキャストで型を与える。
    const auto rtl_get_version =
        reinterpret_cast<RtlGetVersionFunction>(GetProcAddress(ntdll, "RtlGetVersion"));
    if (rtl_get_version == nullptr) {
        return "OS: 不明";
    }
    OSVERSIONINFOW info{};
    info.dwOSVersionInfoSize = sizeof(info);
    if (rtl_get_version(&info) != 0) {
        return "OS: 不明";
    }
    return "OS: Windows " + std::to_string(info.dwMajorVersion) + "." +
           std::to_string(info.dwMinorVersion) + "." + std::to_string(info.dwBuildNumber);
}

[[nodiscard]] std::string architecture_name(WORD architecture) {
    switch (architecture) {
        case PROCESSOR_ARCHITECTURE_AMD64:
            return "x64";
        case PROCESSOR_ARCHITECTURE_ARM64:
            return "ARM64";
        case PROCESSOR_ARCHITECTURE_INTEL:
            return "x86";
        default:
            return "不明";
    }
}

[[nodiscard]] std::string cpu_line() {
    SYSTEM_INFO info{};
    GetNativeSystemInfo(&info);
    return "CPU: " + architecture_name(info.wProcessorArchitecture) + "、論理プロセッサー " +
           std::to_string(info.dwNumberOfProcessors);
}

[[nodiscard]] std::string memory_line() {
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status) == 0) {
        return "メモリ: 不明";
    }
    constexpr std::uint64_t kMiB = std::uint64_t{1024} * 1024;
    return "メモリ: " + std::to_string(status.ullTotalPhys / kMiB) + " MiB（空き " +
           std::to_string(status.ullAvailPhys / kMiB) + " MiB）";
}

}  // namespace

std::vector<std::string> describe_system() {
    return {os_line(), cpu_line(), memory_line()};
}

}  // namespace vocroz::pa_desktop::win
