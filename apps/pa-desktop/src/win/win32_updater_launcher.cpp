// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_updater_launcher.h の実装。

#include "win/win32_updater_launcher.h"

#include <algorithm>
#include <memory>
#include <system_error>
#include <utility>

#include <windows.h>

#include "command_line.h"

namespace vocroz::pa_desktop::win {
namespace {

// 標準出力から読む上限。pa-updater が書くのはバージョンの 1 行だけなので、短くてよい。
// 上限を設けるのは、想定外の出力でメモリを使い続けないため。
constexpr std::size_t kMaxOutputBytes = 256;
// 標準出力のパイプの大きさ。kMaxOutputBytes より大きくし、pa-updater
// が書き込みで止まらないようにする。
constexpr DWORD kOutputPipeBytes = 4096;

[[nodiscard]] std::wstring wide_from_utf8(const std::string& utf8) {
    // std::filesystem::path は Windows で UTF-8（char8_t）からワイド文字列に変換できる。
    return std::filesystem::path{std::u8string(utf8.begin(), utf8.end())}.wstring();
}

[[nodiscard]] std::wstring base_command_line(const std::filesystem::path& executable,
                                             std::wstring_view command,
                                             const std::filesystem::path& data_dir) {
    std::wstring line = quote_argument(executable.wstring());
    line += L' ';
    line += command;
    line += L' ';
    line += quote_argument(L"--data-dir=" + data_dir.wstring());
    return line;
}

void close_handle(void*& handle) noexcept {
    if (handle != nullptr) {
        ::CloseHandle(static_cast<HANDLE>(handle));
        handle = nullptr;
    }
}

}  // namespace

Win32UpdaterLauncher::Win32UpdaterLauncher(std::filesystem::path executable,
                                           const std::filesystem::path& data_dir,
                                           const std::vector<std::string>& restart_args,
                                           common::Logger& logger)
    : executable_(std::move(executable)), logger_(logger) {
    check_command_line_ = base_command_line(executable_, L"--check", data_dir);
    // 起動スタブに渡す引数は "--" の後ろに並べる（pa-updater の launch_options.h）。
    apply_command_line_ = base_command_line(executable_, L"--apply --restart", data_dir);
    apply_command_line_ += L" --";
    for (const auto& arg : restart_args) {
        apply_command_line_ += L' ';
        apply_command_line_ += quote_argument(wide_from_utf8(arg));
    }
}

Win32UpdaterLauncher::~Win32UpdaterLauncher() {
    close_check();
}

bool Win32UpdaterLauncher::start_check() {
    close_check();
    std::error_code error;
    if (!std::filesystem::is_regular_file(executable_, error)) {
        logger_.log(common::LogLevel::kWarning, "pa-updater の実行ファイルが見つかりません");
        return false;
    }
    SECURITY_ATTRIBUTES inheritable{};
    inheritable.nLength = sizeof(inheritable);
    inheritable.bInheritHandle = TRUE;
    HANDLE read_end = nullptr;
    HANDLE write_end = nullptr;
    if (!::CreatePipe(&read_end, &write_end, &inheritable, kOutputPipeBytes)) {
        logger_.log(common::LogLevel::kWarning, "pa-updater の出力のパイプを作れません");
        return false;
    }
    // 読む側は子に渡さない。
    ::SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);

    // 子に継承させるハンドルを、標準出力のパイプだけに限る。remote-pa のほかのハンドル
    // （エンジンのパイプなど）を pa-updater に渡さないため。
    SIZE_T attribute_size = 0;
    ::InitializeProcThreadAttributeList(nullptr, 1, 0, &attribute_size);
    auto attribute_buffer = std::make_unique<std::byte[]>(attribute_size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attribute_buffer.get());
    bool started = false;
    PROCESS_INFORMATION info{};
    if (::InitializeProcThreadAttributeList(attributes, 1, 0, &attribute_size)) {
        HANDLE inherited[] = {write_end};
        if (::UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                        sizeof(inherited), nullptr, nullptr)) {
            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = sizeof(startup);
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdOutput = write_end;
            startup.lpAttributeList = attributes;
            std::wstring line = check_command_line_;
            const std::wstring working_dir = executable_.parent_path().wstring();
            // コンソールは作らない（pa-updater は画面を持たない）。作業フォルダは
            // バージョン別フォルダにして、相対パスの DLL 探索が別の版を拾わないようにする。
            started = ::CreateProcessW(executable_.c_str(), line.data(), nullptr, nullptr, TRUE,
                                       CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                                       working_dir.c_str(), &startup.StartupInfo, &info) != 0;
        }
        ::DeleteProcThreadAttributeList(attributes);
    }
    // 書く側は子だけが持つ。子が終われば、読む側で終わりがわかる。
    ::CloseHandle(write_end);
    if (!started) {
        ::CloseHandle(read_end);
        logger_.log(common::LogLevel::kWarning, "pa-updater --check を起動できません");
        return false;
    }
    ::CloseHandle(info.hThread);
    check_process_ = info.hProcess;
    check_output_ = read_end;
    output_.clear();
    logger_.log(common::LogLevel::kInfo, "更新を確認しています（pa-updater --check）");
    return true;
}

std::optional<update::ports::UpdaterExit> Win32UpdaterLauncher::poll_check() {
    if (check_process_ == nullptr) {
        return std::nullopt;
    }
    // 実行中も読み、パイプがいっぱいで pa-updater が止まらないようにする。
    read_available_output();
    if (::WaitForSingleObject(static_cast<HANDLE>(check_process_), 0) != WAIT_OBJECT_0) {
        return std::nullopt;
    }
    read_available_output();
    DWORD code = 0;
    if (!::GetExitCodeProcess(static_cast<HANDLE>(check_process_), &code)) {
        code = 1;
    }
    update::ports::UpdaterExit exit{static_cast<int>(code), std::move(output_)};
    close_check();
    logger_.log(common::LogLevel::kInfo,
                "更新の確認が終わりました（終了コード " + std::to_string(exit.code) + "）");
    return exit;
}

bool Win32UpdaterLauncher::start_apply() {
    std::error_code error;
    if (!std::filesystem::is_regular_file(executable_, error)) {
        logger_.log(common::LogLevel::kError, "pa-updater の実行ファイルが見つかりません");
        return false;
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    std::wstring line = apply_command_line_;
    const std::wstring working_dir = executable_.parent_path().wstring();
    // remote-pa はこの後終わるので、待たずにハンドルを閉じる。適用と再起動は pa-updater が行う。
    if (!::CreateProcessW(executable_.c_str(), line.data(), nullptr, nullptr, FALSE,
                          CREATE_NO_WINDOW, nullptr, working_dir.c_str(), &startup, &info)) {
        logger_.log(common::LogLevel::kError, "pa-updater --apply を起動できません");
        return false;
    }
    ::CloseHandle(info.hThread);
    ::CloseHandle(info.hProcess);
    logger_.log(common::LogLevel::kInfo, "更新を適用して再起動します（pa-updater --apply）");
    return true;
}

void Win32UpdaterLauncher::read_available_output() {
    if (check_output_ == nullptr) {
        return;
    }
    const auto pipe = static_cast<HANDLE>(check_output_);
    // 読めるぶんだけ読む。PeekNamedPipe で確かめてから読み、ReadFile で待たないようにする。
    while (true) {
        DWORD available = 0;
        if (!::PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) || available == 0) {
            return;
        }
        char buffer[kMaxOutputBytes];
        DWORD read = 0;
        const DWORD wanted = std::min<DWORD>(available, static_cast<DWORD>(sizeof(buffer)));
        if (!::ReadFile(pipe, buffer, wanted, &read, nullptr) || read == 0) {
            return;
        }
        // 上限を超えたぶんは読み捨てる（パイプを空けて pa-updater を止めないため）。
        const std::size_t room = kMaxOutputBytes - std::min(kMaxOutputBytes, output_.size());
        output_.append(buffer, std::min<std::size_t>(room, read));
    }
}

void Win32UpdaterLauncher::close_check() noexcept {
    close_handle(check_process_);
    close_handle(check_output_);
}

}  // namespace vocroz::pa_desktop::win
