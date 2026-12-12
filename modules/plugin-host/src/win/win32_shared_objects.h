// SPDX-License-Identifier: AGPL-3.0-only
//
// 名前付きの共有メモリ（ページファイルを裏付けにしたファイルマッピング）と合図（自動リセットの
// イベント）の Win32 実装（docs/adr/0063-plugin-out-of-process.md）。
// 名前は Local\\ の名前空間（ログオンのセッションごと）に置き、作るときは同じ名前のものがあれば
// 失敗にする。同じセッションのほかのプロセスが先に同じ名前で作って横取りするのを防ぐため。
#pragma once

#include <chrono>
#include <span>

#include <windows.h>

#include "vocroz/plugin_host/ports/block_signal.h"
#include "vocroz/plugin_host/ports/shared_block_memory.h"

namespace vocroz::plugin_host {

/// ファイルマッピングによる共有メモリ。
class Win32SharedBlockMemory final : public SharedBlockMemory {
public:
    /// @param mapping ファイルマッピングのハンドル（所有する）
    /// @param data    MapViewOfFile で対応付けた範囲（所有する）
    Win32SharedBlockMemory(HANDLE mapping, std::span<std::byte> data) noexcept;
    ~Win32SharedBlockMemory() override;
    Win32SharedBlockMemory(const Win32SharedBlockMemory&) = delete;
    Win32SharedBlockMemory& operator=(const Win32SharedBlockMemory&) = delete;

    [[nodiscard]] std::span<std::byte> bytes() const noexcept override;

private:
    HANDLE mapping_;
    std::span<std::byte> data_;
};

/// 自動リセットのイベントによる合図。
class Win32BlockSignal final : public BlockSignal {
public:
    /// @param event イベントのハンドル（所有する）
    explicit Win32BlockSignal(HANDLE event) noexcept;
    ~Win32BlockSignal() override;
    Win32BlockSignal(const Win32BlockSignal&) = delete;
    Win32BlockSignal& operator=(const Win32BlockSignal&) = delete;

    void notify() noexcept VOCROZ_NONBLOCKING override;
    [[nodiscard]] bool wait_for(std::chrono::milliseconds timeout) noexcept override;

private:
    HANDLE event_;
};

}  // namespace vocroz::plugin_host
