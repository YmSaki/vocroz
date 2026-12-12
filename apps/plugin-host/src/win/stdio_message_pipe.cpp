// SPDX-License-Identifier: AGPL-3.0-only
//
// stdio_message_pipe.h の実装。

#include "win/stdio_message_pipe.h"

#include <algorithm>
#include <array>
#include <cstdio>

#include <windows.h>

namespace vocroz::plugin_host_app::win {
namespace {

constexpr DWORD kReadChunkBytes = 4096;

// このプロセスだけが使う複製を作る（子プロセスに受け継がせない）。
HANDLE duplicate_private(HANDLE handle) {
    HANDLE copy = nullptr;
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE ||
        !::DuplicateHandle(::GetCurrentProcess(), handle, ::GetCurrentProcess(), &copy, 0, FALSE,
                           DUPLICATE_SAME_ACCESS)) {
        return nullptr;
    }
    return copy;
}

}  // namespace

std::unique_ptr<StdioMessagePipe> StdioMessagePipe::take_standard_handles() {
    HANDLE input = duplicate_private(::GetStdHandle(STD_INPUT_HANDLE));
    HANDLE output = duplicate_private(::GetStdHandle(STD_OUTPUT_HANDLE));
    if (input == nullptr || output == nullptr) {
        if (input != nullptr) {
            ::CloseHandle(input);
        }
        if (output != nullptr) {
            ::CloseHandle(output);
        }
        return nullptr;
    }
    // CRT の stdin と stdout を捨て先につなぎ替える。元のハンドルは CRT が閉じるが、複製を
    // 持っているのでパイプは閉じない。CRT は 0〜2 番のつなぎ替えで Win32 の標準ハンドルも
    // 差し替えるが、CRT を使わずに標準ハンドルへ書くプラグインのために、明示的にも差し替える。
    FILE* reopened = nullptr;
    (void)::freopen_s(&reopened, "NUL", "r", stdin);
    (void)::freopen_s(&reopened, "NUL", "w", stdout);
    HANDLE null_device =
        ::CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                      nullptr, OPEN_EXISTING, 0, nullptr);
    if (null_device != INVALID_HANDLE_VALUE) {
        ::SetStdHandle(STD_INPUT_HANDLE, null_device);
        ::SetStdHandle(STD_OUTPUT_HANDLE, null_device);
    }
    return std::make_unique<StdioMessagePipe>(input, output);
}

StdioMessagePipe::StdioMessagePipe(void* input, void* output) noexcept
    : input_(input), output_(output) {}

StdioMessagePipe::~StdioMessagePipe() {
    ::CloseHandle(static_cast<HANDLE>(input_));
    ::CloseHandle(static_cast<HANDLE>(output_));
}

std::optional<std::string> StdioMessagePipe::read_line(std::size_t max_bytes) {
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
        if (!::ReadFile(static_cast<HANDLE>(input_), chunk.data(), kReadChunkBytes, &read,
                        nullptr) ||
            read == 0) {
            ended_ = true;
            return std::nullopt;
        }
        buffer_.append(chunk.data(), read);
    }
}

void StdioMessagePipe::write_line(std::string_view line) {
    std::string data{line};
    data.push_back('\n');
    std::size_t sent = 0;
    while (sent < data.size()) {
        DWORD written = 0;
        const auto chunk = static_cast<DWORD>(std::min<std::size_t>(data.size() - sent, MAXDWORD));
        if (!::WriteFile(static_cast<HANDLE>(output_), data.data() + sent, chunk, &written,
                         nullptr) ||
            written == 0) {
            return;
        }
        sent += written;
    }
}

void suppress_crash_dialogs() noexcept {
    ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
}

}  // namespace vocroz::plugin_host_app::win
