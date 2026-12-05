// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_single_instance.h の実装。

#include "win/win32_single_instance.h"

#include <string>
#include <utility>

#include <windows.h>

#include "vocroz/ipc/factories.h"

#include "instance_scope.h"

namespace vocroz::pa_desktop::win {
namespace {

// 範囲の名前は ASCII だけなので、そのまま広げる。
std::wstring widen_ascii(const std::string& ascii) {
    return std::wstring(ascii.begin(), ascii.end());
}

std::string to_utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

}  // namespace

std::optional<Win32SingleInstance> Win32SingleInstance::acquire(
    const std::filesystem::path& data_dir, Mode mode) {
    const auto sid = ipc::current_user_sid_utf8();
    if (!sid) {
        return std::nullopt;
    }
    const std::wstring scope =
        widen_ascii(make_instance_scope_name(sid.value(), to_utf8(data_dir), mode));
    // Local\ はログオンセッションごとの名前空間。名前に SID を含めるので、同じセッションでも
    // ほかのユーザーの範囲とは重ならない。
    const std::wstring mutex_name = L"Local\\" + scope;
    HANDLE mutex = ::CreateMutexW(nullptr, FALSE, mutex_name.c_str());
    if (mutex == nullptr) {
        return std::nullopt;
    }
    const bool first = ::GetLastError() != ERROR_ALREADY_EXISTS;
    return Win32SingleInstance{mutex, first, L"\\\\.\\pipe\\" + scope};
}

Win32SingleInstance::Win32SingleInstance(void* mutex, bool first, std::wstring pipe_name) noexcept
    : mutex_(mutex), first_(first), pipe_name_(std::move(pipe_name)) {}

Win32SingleInstance::~Win32SingleInstance() {
    if (mutex_ != nullptr) {
        ::CloseHandle(mutex_);
    }
}

Win32SingleInstance::Win32SingleInstance(Win32SingleInstance&& other) noexcept
    : mutex_(std::exchange(other.mutex_, nullptr)),
      first_(other.first_),
      pipe_name_(std::move(other.pipe_name_)) {}

Win32SingleInstance& Win32SingleInstance::operator=(Win32SingleInstance&& other) noexcept {
    if (this != &other) {
        if (mutex_ != nullptr) {
            ::CloseHandle(mutex_);
        }
        mutex_ = std::exchange(other.mutex_, nullptr);
        first_ = other.first_;
        pipe_name_ = std::move(other.pipe_name_);
    }
    return *this;
}

bool Win32SingleInstance::first() const noexcept {
    return first_;
}

const std::wstring& Win32SingleInstance::pipe_name() const noexcept {
    return pipe_name_;
}

void allow_existing_instance_to_come_forward() {
    // 既存のインスタンスのプロセス ID はパイプの向こうにあり、ipc の経路からは見えない。
    // ASFW_ANY でも、許可は次に前面化を求めたプロセス 1 つにしか効かず、利用者の入力で解ける。
    ::AllowSetForegroundWindow(ASFW_ANY);
}

}  // namespace vocroz::pa_desktop::win
