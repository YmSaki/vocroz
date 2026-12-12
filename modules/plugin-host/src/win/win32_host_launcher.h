// SPDX-License-Identifier: AGPL-3.0-only
//
// ホストのプロセスの Win32 実装（docs/adr/0063-plugin-out-of-process.md）。
// 標準入力と標準出力は名前のないパイプにつなぎ、継承させるハンドルはその 2 つと標準エラーの
// 捨て先だけに限る（PROC_THREAD_ATTRIBUTE_HANDLE_LIST）。ホストは、閉じたら中のプロセスを
// 終わらせるジョブオブジェクトに入れ、pa-engine が落ちてもホストが残らないようにする。
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include <windows.h>

#include "vocroz/plugin_host/ports/host_process.h"

namespace vocroz::plugin_host {

/// CreateProcess で起動したホスト。
class Win32HostProcess final : public HostProcess {
public:
    /// @param process プロセスのハンドル（所有する）
    /// @param input   ホストの標準入力へ書くパイプの端（所有する）
    /// @param output  ホストの標準出力を読むパイプの端（所有する）
    Win32HostProcess(HANDLE process, HANDLE input, HANDLE output) noexcept;
    ~Win32HostProcess() override;
    Win32HostProcess(const Win32HostProcess&) = delete;
    Win32HostProcess& operator=(const Win32HostProcess&) = delete;

    [[nodiscard]] bool write_line(std::string_view line) override;
    [[nodiscard]] std::optional<std::string> read_line(std::size_t max_bytes) override;
    void close_input() override;
    [[nodiscard]] bool wait_for_exit(std::chrono::milliseconds timeout) override;
    void terminate() override;

private:
    HANDLE process_;
    HANDLE input_;
    HANDLE output_;
    // 読み出し用のスレッドだけが使う。
    std::string buffer_;
    bool ended_ = false;
};

/// CreateProcess でホストを起動するランチャー。起動したホストはすべて 1 つのジョブに入れる。
class Win32HostLauncher final : public HostLauncher {
public:
    /// @param executable ホストの実行ファイル
    /// @param arguments  プログラム名の後に渡す引数（UTF-8。空白と '"' を含まないこと）
    Win32HostLauncher(std::filesystem::path executable, std::vector<std::string> arguments);
    ~Win32HostLauncher() override;
    Win32HostLauncher(const Win32HostLauncher&) = delete;
    Win32HostLauncher& operator=(const Win32HostLauncher&) = delete;

    [[nodiscard]] common::Result<std::unique_ptr<HostProcess>, HostLaunchError> launch() override;

private:
    [[nodiscard]] bool ensure_job();

    std::filesystem::path executable_;
    std::wstring arguments_;
    HANDLE job_ = nullptr;
};

}  // namespace vocroz::plugin_host
