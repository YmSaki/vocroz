// SPDX-License-Identifier: AGPL-3.0-only
//
// crash_dump_handler.h の Windows の実装。

// clang-format off
#include <windows.h>
#include <dbghelp.h>
// clang-format on

#include <array>
#include <cwchar>
#include <string>
#include <system_error>
#include <vector>

#include "vocroz/persistence/crash_dump_handler.h"
#include "vocroz/persistence/crash_dump_names.h"

#include "crash_dump_retention.h"
#include "persistence_constants.h"

namespace vocroz::persistence {
namespace {

// プロセス名の長さの上限。ファイル名の残り（日時、pid、拡張子）と合わせて、パスの余白に収める。
constexpr std::size_t kMaxProcessNameLength = 16;

// フォルダのパスに足すファイル名の分の余白。"\" + プロセス名 + "-YYYYMMDD-HHMMSS-<pid 10 桁>.dmp"
// と終端が収まる長さにする。
constexpr std::size_t kFileNameRoom = 64;

// フィルターは引数で文脈を受け取れないので、置き場所とプロセス名はここに 1 回だけ書く。
// 書くのは install のときだけで、以降は読むだけ（クラッシュの最中にヒープを使わないよう、
// 固定長の配列に先に用意しておく）。
std::array<wchar_t, MAX_PATH> g_crash_dir{};
std::array<wchar_t, kMaxProcessNameLength + 1> g_process_name{};

LONG WINAPI write_minidump(EXCEPTION_POINTERS* exception) {
    SYSTEMTIME now{};
    ::GetLocalTime(&now);
    // 名前の順が作成の順になるよう、日時をプロセス名の直後に置く（crash_dump_retention.h）。
    std::array<wchar_t, MAX_PATH> path{};
    const int written =
        std::swprintf(path.data(), path.size(), L"%ls\\%ls-%04u%02u%02u-%02u%02u%02u-%lu.dmp",
                      g_crash_dir.data(), g_process_name.data(), now.wYear, now.wMonth, now.wDay,
                      now.wHour, now.wMinute, now.wSecond, ::GetCurrentProcessId());
    if (written <= 0) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    HANDLE file = ::CreateFileW(path.data(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    MINIDUMP_EXCEPTION_INFORMATION info{};
    info.ThreadId = ::GetCurrentThreadId();
    info.ExceptionPointers = exception;
    info.ClientPointers = FALSE;
    ::MiniDumpWriteDump(::GetCurrentProcess(), ::GetCurrentProcessId(), file, MiniDumpWithDataSegs,
                        exception != nullptr ? &info : nullptr, nullptr, nullptr);
    ::CloseHandle(file);
    // ダンプを書いたら OS の既定の処理（プロセスの終了）に任せる。続けて動かすと、
    // 壊れた状態のまま音を出しうる。
    return EXCEPTION_CONTINUE_SEARCH;
}

[[nodiscard]] bool is_valid_process_name(std::string_view name) {
    if (name.empty() || name.size() > kMaxProcessNameLength) {
        return false;
    }
    for (const char c : name) {
        const bool ok =
            (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

void remove_stale_dumps(const std::filesystem::path& crash_dir, std::string_view file_prefix,
                        common::Logger& logger) {
    std::error_code error;
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(crash_dir, error)) {
        if (entry.is_regular_file(error)) {
            const auto name = entry.path().filename().u8string();
            names.emplace_back(name.begin(), name.end());
        }
    }
    for (const auto& name :
         select_stale_crash_dumps(names, file_prefix, kCrashDumpsKeptAtStartup)) {
        const std::u8string u8name(name.begin(), name.end());
        if (!std::filesystem::remove(crash_dir / std::filesystem::path{u8name}, error)) {
            logger.log(common::LogLevel::kWarning, "古いクラッシュダンプを消せませんでした");
        }
    }
}

}  // namespace

void install_minidump_crash_handler(const std::filesystem::path& crash_dir,
                                    std::string_view process_name, common::Logger& logger) {
    if (!is_valid_process_name(process_name)) {
        logger.log(common::LogLevel::kWarning,
                   "クラッシュダンプのファイル名に使えないプロセス名のため、ダンプを書きません");
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(crash_dir, error);
    if (error) {
        logger.log(common::LogLevel::kWarning,
                   "クラッシュダンプのフォルダを作れないため、ダンプを書きません");
        return;
    }
    const std::wstring dir = crash_dir.wstring();
    if (dir.size() >= g_crash_dir.size() - kFileNameRoom) {
        // ファイル名を足すと MAX_PATH を超えるので、書けない。
        logger.log(common::LogLevel::kWarning,
                   "データフォルダのパスが長すぎるため、クラッシュダンプを書きません");
        return;
    }
    const std::string file_prefix = crash_dump_file_prefix(process_name);
    remove_stale_dumps(crash_dir, file_prefix, logger);
    std::wmemcpy(g_crash_dir.data(), dir.c_str(), dir.size() + 1);
    // プロセス名は英数字とハイフンだけなので、1 文字ずつ広げてよい。
    for (std::size_t i = 0; i < process_name.size(); ++i) {
        g_process_name[i] = static_cast<wchar_t>(process_name[i]);
    }
    g_process_name[process_name.size()] = L'\0';
    // Windows のエラー報告のダイアログを出さない。出すと閉じられるまでプロセスが残り、
    // pa-engine では remote-pa がエンジンの異常終了に気付けず、remote-pa では子機の送信や
    // 画面が止まったまま残る。
    ::SetErrorMode(::GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    ::SetUnhandledExceptionFilter(write_minidump);
}

}  // namespace vocroz::persistence
