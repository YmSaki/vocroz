// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_video_process_launcher.h の実装。

#include "win/win32_video_process_launcher.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <windows.h>

namespace vocroz::engine::win {
namespace {

// TerminateProcess は終了を始めるだけなので、終わってパイプが閉じるまで少し待つ。次に起動する
// pa-video が、終わらせたプロセスの接続の後始末と重ならないようにするため。
constexpr DWORD kTerminateWaitMs = 1000;
// 強制的に終わらせたときの終了コード。
constexpr UINT kTerminatedExitCode = 1;

// CommandLineToArgvW の規則で 1 つの引数にくくる（apps/pa-desktop の command_line.cpp
// と同じ規則）。
std::wstring quote_argument(std::wstring_view argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) {
        return std::wstring{argument};
    }
    std::wstring quoted = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t c : argument) {
        if (c == L'\\') {
            ++backslashes;
            continue;
        }
        quoted.append(c == L'"' ? backslashes * 2 + 1 : backslashes, L'\\');
        backslashes = 0;
        quoted += c;
    }
    quoted.append(backslashes * 2, L'\\');
    quoted += L'"';
    return quoted;
}

class Win32VideoProcess final : public VideoProcess {
public:
    explicit Win32VideoProcess(HANDLE process) noexcept : process_(process) {}
    Win32VideoProcess(const Win32VideoProcess&) = delete;
    Win32VideoProcess& operator=(const Win32VideoProcess&) = delete;
    ~Win32VideoProcess() override {
        ::CloseHandle(process_);
    }

    bool has_exited() override {
        return ::WaitForSingleObject(process_, 0) == WAIT_OBJECT_0;
    }

    bool wait_for_exit(std::chrono::milliseconds timeout) override {
        return ::WaitForSingleObject(process_, static_cast<DWORD>(timeout.count())) ==
               WAIT_OBJECT_0;
    }

    void terminate() override {
        if (has_exited()) {
            return;
        }
        ::TerminateProcess(process_, kTerminatedExitCode);
        ::WaitForSingleObject(process_, kTerminateWaitMs);
    }

private:
    HANDLE process_;
};

// 起動のための属性の一覧（継承させるハンドルの一覧）。破棄で後始末をする。
class AttributeList {
public:
    explicit AttributeList(HANDLE* inherited) {
        SIZE_T size = 0;
        ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        buffer_.resize(size);
        auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer_.data());
        if (!::InitializeProcThreadAttributeList(list, 1, 0, &size)) {
            return;
        }
        initialized_ = true;
        if (::UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                        sizeof(HANDLE), nullptr, nullptr)) {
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

    /// 用意できなければ null。
    [[nodiscard]] LPPROC_THREAD_ATTRIBUTE_LIST get() const noexcept {
        return list_;
    }

private:
    std::vector<std::byte> buffer_;
    bool initialized_ = false;
    LPPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
};

}  // namespace

Win32VideoProcessLauncher::Win32VideoProcessLauncher(std::filesystem::path executable,
                                                     const std::filesystem::path& data_dir,
                                                     std::string_view log_level, void* feed_memory,
                                                     common::Logger& logger)
    : executable_(std::move(executable)), feed_memory_(feed_memory), logger_(logger) {
    // パイプの名前は pa-video がデータフォルダから導くので渡さない（pa-engine と同じ規則）。
    arguments_ = quote_argument(L"--data-dir=" + data_dir.wstring());
    arguments_ += L' ';
    arguments_ +=
        quote_argument(L"--log-level=" + std::wstring(log_level.begin(), log_level.end()));
}

Win32VideoProcessLauncher::~Win32VideoProcessLauncher() {
    if (job_ != nullptr) {
        ::CloseHandle(static_cast<HANDLE>(job_));
    }
}

bool Win32VideoProcessLauncher::ensure_job() {
    if (job_ != nullptr) {
        return true;
    }
    HANDLE job = ::CreateJobObjectW(nullptr, nullptr);
    if (job == nullptr) {
        return false;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    // KILL_ON_JOB_CLOSE: pa-engine が異常終了してジョブのハンドルが閉じたら、pa-video も終わる。
    // DIE_ON_UNHANDLED_EXCEPTION: pa-video が落ちたときにエラー報告の画面を出して止まったままに
    // ならず、すぐに終わる。Supervisor が終了に気付いて起動し直せるように。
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

common::Result<std::unique_ptr<VideoProcess>, VideoLaunchError>
Win32VideoProcessLauncher::launch() {
    std::error_code error;
    if (!std::filesystem::is_regular_file(executable_, error)) {
        logger_.log(common::LogLevel::kError, "pa-video の実行ファイルが見つかりません");
        return common::make_unexpected(VideoLaunchError::kExecutableMissing);
    }
    if (!ensure_job()) {
        logger_.log(common::LogLevel::kError, "pa-video のジョブオブジェクトを作れません");
        return common::make_unexpected(VideoLaunchError::kSystemError);
    }
    // 共有メモリのハンドルは継承できない形で持っているので、この起動のためだけに継承できる
    // 複製を作り、それだけを継承させる。起動の後は閉じる（子プロセスには複製が残る）。
    HANDLE inherited = nullptr;
    if (!::DuplicateHandle(::GetCurrentProcess(), static_cast<HANDLE>(feed_memory_),
                           ::GetCurrentProcess(), &inherited, 0, TRUE, DUPLICATE_SAME_ACCESS)) {
        logger_.log(common::LogLevel::kError, "共有メモリのハンドルを複製できません");
        return common::make_unexpected(VideoLaunchError::kSystemError);
    }
    const AttributeList attributes(&inherited);
    if (attributes.get() == nullptr) {
        ::CloseHandle(inherited);
        logger_.log(common::LogLevel::kError, "pa-video の起動の属性を用意できません");
        return common::make_unexpected(VideoLaunchError::kSystemError);
    }

    std::wstring line = quote_argument(executable_.wstring());
    line += L' ';
    line += arguments_;
    line += L" --audio-feed=" + std::to_wstring(reinterpret_cast<std::uintptr_t>(inherited));

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = attributes.get();
    PROCESS_INFORMATION info{};
    // 作業フォルダはバージョン別フォルダにし、相対パスの DLL 探索が別のバージョンを拾わないように
    // する。ジョブに入れてから動かすため、止めた状態で作る。
    const std::wstring working_dir = executable_.parent_path().wstring();
    const BOOL created =
        ::CreateProcessW(executable_.c_str(), line.data(), nullptr, nullptr, TRUE,
                         EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | CREATE_SUSPENDED |
                             BELOW_NORMAL_PRIORITY_CLASS,
                         nullptr, working_dir.c_str(), &startup.StartupInfo, &info);
    ::CloseHandle(inherited);
    if (!created) {
        logger_.log(common::LogLevel::kError, "pa-video を起動できません");
        return common::make_unexpected(VideoLaunchError::kSystemError);
    }
    if (!::AssignProcessToJobObject(static_cast<HANDLE>(job_), info.hProcess)) {
        // ジョブに入らない pa-video は、pa-engine が落ちたときに残りうるので動かさない。
        ::TerminateProcess(info.hProcess, kTerminatedExitCode);
        ::CloseHandle(info.hThread);
        ::CloseHandle(info.hProcess);
        logger_.log(common::LogLevel::kError, "pa-video をジョブオブジェクトに入れられません");
        return common::make_unexpected(VideoLaunchError::kSystemError);
    }
    ::ResumeThread(info.hThread);
    ::CloseHandle(info.hThread);
    return std::unique_ptr<VideoProcess>{std::make_unique<Win32VideoProcess>(info.hProcess)};
}

}  // namespace vocroz::engine::win
