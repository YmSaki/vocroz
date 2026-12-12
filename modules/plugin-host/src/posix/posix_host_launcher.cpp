// SPDX-License-Identifier: AGPL-3.0-only
//
// posix_host_launcher.h の実装と、make_host_launcher()（factories.h）の POSIX 版。

#include "posix/posix_host_launcher.h"

#include <array>
#include <cerrno>
#include <csignal>
#include <system_error>
#include <thread>
#include <utility>

#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "vocroz/plugin_host/factories.h"

extern char** environ;

namespace vocroz::plugin_host {
namespace {

using common::make_unexpected;

// 終わるのを確かめる間隔。テストのための実装なので、待ちの精度より単純さを取る。
constexpr std::chrono::milliseconds kExitPollInterval{1};
constexpr std::size_t kReadChunkBytes = 4096;

}  // namespace

PosixHostProcess::PosixHostProcess(pid_t pid, int socket) noexcept : pid_(pid), socket_(socket) {}

PosixHostProcess::~PosixHostProcess() {
    terminate();
    ::close(socket_);
}

bool PosixHostProcess::write_line(std::string_view line) {
    if (closed_) {
        return false;
    }
    std::string data{line};
    data.push_back('\n');
    std::size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t written =
            ::send(socket_, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (written < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        sent += static_cast<std::size_t>(written);
    }
    return true;
}

std::optional<std::string> PosixHostProcess::read_line(std::size_t max_bytes) {
    for (;;) {
        if (ended_) {
            return std::nullopt;
        }
        const auto newline = buffer_.find('\n');
        if (newline != std::string::npos) {
            std::string line = buffer_.substr(0, newline);
            buffer_.erase(0, newline + 1);
            return line;
        }
        if (buffer_.size() > max_bytes) {
            ended_ = true;
            return std::nullopt;
        }
        std::array<char, kReadChunkBytes> chunk{};
        const ssize_t read = ::recv(socket_, chunk.data(), chunk.size(), 0);
        if (read < 0 && errno == EINTR) {
            continue;
        }
        if (read <= 0) {
            ended_ = true;
            return std::nullopt;
        }
        buffer_.append(chunk.data(), static_cast<std::size_t>(read));
    }
}

void PosixHostProcess::close_input() {
    if (!closed_) {
        closed_ = true;
        ::shutdown(socket_, SHUT_WR);
    }
}

bool PosixHostProcess::reap(bool block) noexcept {
    if (reaped_) {
        return true;
    }
    int status = 0;
    const pid_t result = ::waitpid(pid_, &status, block ? 0 : WNOHANG);
    if (result == pid_ || (result < 0 && errno == ECHILD)) {
        reaped_ = true;
    }
    return reaped_;
}

bool PosixHostProcess::wait_for_exit(std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!reap(false)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(kExitPollInterval);
    }
    return true;
}

void PosixHostProcess::terminate() {
    if (reap(false)) {
        return;
    }
    ::kill(pid_, SIGKILL);
    (void)reap(true);
}

PosixHostLauncher::PosixHostLauncher(std::filesystem::path executable,
                                     std::vector<std::string> arguments)
    : executable_(std::move(executable)), arguments_(std::move(arguments)) {}

common::Result<std::unique_ptr<HostProcess>, HostLaunchError> PosixHostLauncher::launch() {
    std::error_code error;
    if (!std::filesystem::is_regular_file(executable_, error)) {
        return make_unexpected(HostLaunchError::kExecutableMissing);
    }
    std::array<int, 2> sockets{};
    // 並行して起動されるほかの子プロセスにこちらの側を受け継がせないよう、CLOEXEC で作る。
    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets.data()) != 0) {
        return make_unexpected(HostLaunchError::kSystemError);
    }
    posix_spawn_file_actions_t actions;
    ::posix_spawn_file_actions_init(&actions);
    ::posix_spawn_file_actions_adddup2(&actions, sockets[1], STDIN_FILENO);
    ::posix_spawn_file_actions_adddup2(&actions, sockets[1], STDOUT_FILENO);

    std::string program = executable_.string();
    std::vector<char*> argv;
    argv.push_back(program.data());
    for (std::string& argument : arguments_) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int spawned =
        ::posix_spawn(&pid, program.c_str(), &actions, nullptr, argv.data(), environ);
    ::posix_spawn_file_actions_destroy(&actions);
    ::close(sockets[1]);
    if (spawned != 0) {
        ::close(sockets[0]);
        return make_unexpected(HostLaunchError::kSystemError);
    }
    return std::unique_ptr<HostProcess>(std::make_unique<PosixHostProcess>(pid, sockets[0]));
}

std::unique_ptr<HostLauncher> make_host_launcher(std::filesystem::path executable,
                                                 std::vector<std::string> arguments) {
    return std::make_unique<PosixHostLauncher>(std::move(executable), std::move(arguments));
}

}  // namespace vocroz::plugin_host
