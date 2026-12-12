// SPDX-License-Identifier: AGPL-3.0-only
//
// ホストのプロセスの POSIX 実装（posix_spawn と UNIX ドメインソケットの組）。
// アウトオブプロセスのローダー（docs/adr/0063-plugin-out-of-process.md）を Linux の CI で
// 本物のプロセスをまたいで試すためのもので、製品には含めない（AGENTS.md 5.3 の posix/）。
//
// パイプではなくソケットの組を使うのは、終わったホストへ書いたときに SIGPIPE でテストの
// プロセスごと止まらないよう、send() の MSG_NOSIGNAL を使うため。ホストの標準入力と標準出力は
// 同じソケットの片側につなぎ、close_input() は書き込みの向きだけを閉じる。
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include <sys/types.h>

#include "vocroz/plugin_host/ports/host_process.h"

namespace vocroz::plugin_host {

/// posix_spawn で起動したホスト。
class PosixHostProcess final : public HostProcess {
public:
    /// @param pid    起動したプロセス
    /// @param socket ホストの標準入出力につないだソケットの、こちらの側
    PosixHostProcess(pid_t pid, int socket) noexcept;
    ~PosixHostProcess() override;
    PosixHostProcess(const PosixHostProcess&) = delete;
    PosixHostProcess& operator=(const PosixHostProcess&) = delete;

    [[nodiscard]] bool write_line(std::string_view line) override;
    [[nodiscard]] std::optional<std::string> read_line(std::size_t max_bytes) override;
    void close_input() override;
    [[nodiscard]] bool wait_for_exit(std::chrono::milliseconds timeout) override;
    void terminate() override;

private:
    [[nodiscard]] bool reap(bool block) noexcept;

    pid_t pid_;
    int socket_;
    bool reaped_ = false;
    bool closed_ = false;
    // 読み出し用のスレッドだけが使う。
    std::string buffer_;
    bool ended_ = false;
};

/// posix_spawn でホストを起動するランチャー。
class PosixHostLauncher final : public HostLauncher {
public:
    /// @param executable ホストの実行ファイル
    /// @param arguments  プログラム名の後に渡す引数
    PosixHostLauncher(std::filesystem::path executable, std::vector<std::string> arguments);

    [[nodiscard]] common::Result<std::unique_ptr<HostProcess>, HostLaunchError> launch() override;

private:
    std::filesystem::path executable_;
    std::vector<std::string> arguments_;
};

}  // namespace vocroz::plugin_host
