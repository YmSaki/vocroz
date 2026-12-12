// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_host_launcher.h の実装と、make_host_launcher()（factories.h）の Windows 版。

#include "win/win32_host_launcher.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <system_error>
#include <utility>

#include "vocroz/plugin_host/factories.h"

namespace vocroz::plugin_host {
namespace {

using common::make_unexpected;

// TerminateProcess は終了を始めるだけなので、終わってパイプが閉じるまで少し待つ。
constexpr DWORD kTerminateWaitMs = 1000;
// 強制終了したときの終了コード。
constexpr UINT kTerminatedExitCode = 1;
constexpr DWORD kReadChunkBytes = 4096;

// 所有するハンドル。起動の途中で失敗したときの後始末のため。
class OwnedHandle {
public:
    OwnedHandle() noexcept = default;
    explicit OwnedHandle(HANDLE handle) noexcept : handle_(handle) {}
    OwnedHandle(const OwnedHandle&) = delete;
    OwnedHandle& operator=(const OwnedHandle&) = delete;
    ~OwnedHandle() {
        reset();
    }
    void reset() noexcept {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
        }
        handle_ = nullptr;
    }
    [[nodiscard]] HANDLE get() const noexcept {
        return handle_;
    }
    [[nodiscard]] HANDLE* put() noexcept {
        reset();
        return &handle_;
    }
    [[nodiscard]] HANDLE release() noexcept {
        return std::exchange(handle_, nullptr);
    }

private:
    HANDLE handle_ = nullptr;
};

// 起動のための属性の一覧（継承させるハンドルの一覧）。破棄で後始末をする。
class AttributeList {
public:
    AttributeList(HANDLE* inherited, std::size_t count) {
        SIZE_T size = 0;
        ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        buffer_.resize(size);
        auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer_.data());
        if (!::InitializeProcThreadAttributeList(list, 1, 0, &size)) {
            return;
        }
        initialized_ = true;
        if (::UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                        sizeof(HANDLE) * count, nullptr, nullptr)) {
            list_ = list;
        }
    }
    AttributeList(const AttributeList&) = delete;
    AttributeList& operator=(const AttributeList&) = delete;
    ~AttributeList() {
        if (initialized_) {
            ::DeleteProcThreadAttributeList(
                reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer_.data()));
        }
    }
    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST get() const noexcept {
        return list_;
    }

private:
    std::vector<std::byte> buffer_;
    bool initialized_ = false;
    LPPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
};

std::wstring widen(const std::string& utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())).wstring();
}

}  // namespace

Win32HostProcess::Win32HostProcess(HANDLE process, HANDLE input, HANDLE output) noexcept
    : process_(process), input_(input), output_(output) {}

Win32HostProcess::~Win32HostProcess() {
    terminate();
    close_input();
    ::CloseHandle(output_);
    ::CloseHandle(process_);
}

bool Win32HostProcess::write_line(std::string_view line) {
    if (input_ == nullptr) {
        return false;
    }
    std::string data{line};
    data.push_back('\n');
    std::size_t sent = 0;
    while (sent < data.size()) {
        DWORD written = 0;
        const auto chunk = static_cast<DWORD>(std::min<std::size_t>(data.size() - sent, MAXDWORD));
        // ホストが終わっていれば ERROR_NO_DATA などで失敗する（シグナルは起きない）。
        if (!::WriteFile(input_, data.data() + sent, chunk, &written, nullptr) || written == 0) {
            return false;
        }
        sent += written;
    }
    return true;
}

std::optional<std::string> Win32HostProcess::read_line(std::size_t max_bytes) {
    for (;;) {
        if (ended_) {
            return std::nullopt;
        }
        const auto newline = buffer_.find('\n');
        if (newline != std::string::npos) {
            std::string line = buffer_.substr(0, newline);
            buffer_.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r') {
                line.pop_back();
            }
            return line;
        }
        if (buffer_.size() > max_bytes) {
            ended_ = true;
            return std::nullopt;
        }
        std::array<char, kReadChunkBytes> chunk{};
        DWORD read = 0;
        // ホストが終わって書き込みの端が閉じたら ERROR_BROKEN_PIPE で失敗する。
        if (!::ReadFile(output_, chunk.data(), kReadChunkBytes, &read, nullptr) || read == 0) {
            ended_ = true;
            return std::nullopt;
        }
        buffer_.append(chunk.data(), read);
    }
}

void Win32HostProcess::close_input() {
    if (input_ != nullptr) {
        ::CloseHandle(input_);
        input_ = nullptr;
    }
}

bool Win32HostProcess::wait_for_exit(std::chrono::milliseconds timeout) {
    return ::WaitForSingleObject(process_, static_cast<DWORD>(timeout.count())) == WAIT_OBJECT_0;
}

void Win32HostProcess::terminate() {
    if (::WaitForSingleObject(process_, 0) == WAIT_OBJECT_0) {
        return;
    }
    ::TerminateProcess(process_, kTerminatedExitCode);
    ::WaitForSingleObject(process_, kTerminateWaitMs);
}

Win32HostLauncher::Win32HostLauncher(std::filesystem::path executable,
                                     std::vector<std::string> arguments)
    : executable_(std::move(executable)) {
    for (const std::string& argument : arguments) {
        arguments_ += L' ';
        arguments_ += widen(argument);
    }
}

Win32HostLauncher::~Win32HostLauncher() {
    if (job_ != nullptr) {
        ::CloseHandle(job_);
    }
}

bool Win32HostLauncher::ensure_job() {
    if (job_ != nullptr) {
        return true;
    }
    HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
    if (job == nullptr) {
        return false;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    // KILL_ON_JOB_CLOSE: pa-engine が異常終了してジョブのハンドルが閉じたら、ホストも終わる。
    // DIE_ON_UNHANDLED_EXCEPTION: プラグインが落ちたときにエラー報告の画面を出して止まったままに
    // ならず、すぐに終わる。pa-engine がパイプの終わりで気付けるように。
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    if (!::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits,
                                   sizeof(limits))) {
        ::CloseHandle(job);
        return false;
    }
    job_ = job;
    return true;
}

common::Result<std::unique_ptr<HostProcess>, HostLaunchError> Win32HostLauncher::launch() {
    std::error_code error;
    if (!std::filesystem::is_regular_file(executable_, error)) {
        return make_unexpected(HostLaunchError::kExecutableMissing);
    }
    if (!ensure_job()) {
        return make_unexpected(HostLaunchError::kSystemError);
    }
    // ホストに渡す端だけを継承できる形で作り、こちらに残す端は継承させない。
    SECURITY_ATTRIBUTES inheritable{static_cast<DWORD>(sizeof(SECURITY_ATTRIBUTES)), nullptr, TRUE};
    OwnedHandle child_input;
    OwnedHandle parent_input;
    OwnedHandle parent_output;
    OwnedHandle child_output;
    if (!::CreatePipe(child_input.put(), parent_input.put(), &inheritable, 0) ||
        !::CreatePipe(parent_output.put(), child_output.put(), &inheritable, 0) ||
        !::SetHandleInformation(parent_input.get(), HANDLE_FLAG_INHERIT, 0) ||
        !::SetHandleInformation(parent_output.get(), HANDLE_FLAG_INHERIT, 0)) {
        return make_unexpected(HostLaunchError::kSystemError);
    }
    // 標準エラーは捨てる。プラグインの書く文字で pa-engine の出力を汚さないため。
    OwnedHandle null_device(::CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                          &inheritable, OPEN_EXISTING, 0, nullptr));
    if (null_device.get() == INVALID_HANDLE_VALUE) {
        return make_unexpected(HostLaunchError::kSystemError);
    }
    std::array<HANDLE, 3> inherited{child_input.get(), child_output.get(), null_device.get()};
    const AttributeList attributes(inherited.data(), inherited.size());
    if (attributes.get() == nullptr) {
        return make_unexpected(HostLaunchError::kSystemError);
    }

    // Windows のパスは '"' を含められないので、くくるだけで 1 つの引数になる。
    std::wstring line = L"\"" + executable_.wstring() + L"\"" + arguments_;
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = child_input.get();
    startup.StartupInfo.hStdOutput = child_output.get();
    startup.StartupInfo.hStdError = null_device.get();
    startup.lpAttributeList = attributes.get();
    PROCESS_INFORMATION info{};
    // 作業フォルダは実行ファイルのフォルダにし、相対パスの DLL 探索が別のバージョンを拾わないように
    // する。ジョブに入れてから動かすため、止めた状態で作る。
    const std::wstring working_dir = executable_.parent_path().wstring();
    const BOOL created =
        ::CreateProcessW(executable_.c_str(), line.data(), nullptr, nullptr, TRUE,
                         EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED,
                         nullptr, working_dir.c_str(), &startup.StartupInfo, &info);
    // ホストに渡した端は閉じる。残すと、ホストが終わってもパイプの終わりが届かない。
    child_input.reset();
    child_output.reset();
    null_device.reset();
    if (!created) {
        return make_unexpected(HostLaunchError::kSystemError);
    }
    if (!::AssignProcessToJobObject(job_, info.hProcess)) {
        // ジョブに入らないホストは、pa-engine が落ちたときに残りうるので動かさない。
        ::TerminateProcess(info.hProcess, kTerminatedExitCode);
        ::CloseHandle(info.hThread);
        ::CloseHandle(info.hProcess);
        return make_unexpected(HostLaunchError::kSystemError);
    }
    ::ResumeThread(info.hThread);
    ::CloseHandle(info.hThread);
    return std::unique_ptr<HostProcess>(std::make_unique<Win32HostProcess>(
        info.hProcess, parent_input.release(), parent_output.release()));
}

std::unique_ptr<HostLauncher> make_host_launcher(std::filesystem::path executable,
                                                 std::vector<std::string> arguments) {
    return std::make_unique<Win32HostLauncher>(std::move(executable), std::move(arguments));
}

}  // namespace vocroz::plugin_host
