// SPDX-License-Identifier: AGPL-3.0-only
//
// 名前付きの共有メモリ（shm_open）と合図（名前付きセマフォ）の POSIX 実装。
// アウトオブプロセスの受け渡し（docs/adr/0063-plugin-out-of-process.md）を Linux の CI で
// プロセスをまたいで試すためのもので、製品には含めない（AGENTS.md 5.3 の posix/）。
#pragma once

#include <chrono>
#include <cstddef>
#include <span>
#include <string>

#include <semaphore.h>

#include "vocroz/plugin_host/ports/block_signal.h"
#include "vocroz/plugin_host/ports/shared_block_memory.h"

namespace vocroz::plugin_host {

/// shm_open と mmap による共有メモリ。
class PosixSharedBlockMemory final : public SharedBlockMemory {
public:
    /// @param name   shm_open の名前（'/' から始まる）
    /// @param data   対応付けた範囲
    /// @param owner  作った側なら true（破棄するときに名前を消す）
    PosixSharedBlockMemory(std::string name, std::span<std::byte> data, bool owner) noexcept;
    ~PosixSharedBlockMemory() override;
    PosixSharedBlockMemory(const PosixSharedBlockMemory&) = delete;
    PosixSharedBlockMemory& operator=(const PosixSharedBlockMemory&) = delete;

    [[nodiscard]] std::span<std::byte> bytes() const noexcept override;

private:
    std::string name_;
    std::span<std::byte> data_;
    bool owner_;
};

/// 名前付きセマフォによる合図。
class PosixBlockSignal final : public BlockSignal {
public:
    /// @param name      sem_open の名前（'/' から始まる）
    /// @param semaphore 開いたセマフォ
    /// @param owner     作った側なら true（破棄するときに名前を消す）
    PosixBlockSignal(std::string name, sem_t* semaphore, bool owner) noexcept;
    ~PosixBlockSignal() override;
    PosixBlockSignal(const PosixBlockSignal&) = delete;
    PosixBlockSignal& operator=(const PosixBlockSignal&) = delete;

    void notify() noexcept VOCROZ_NONBLOCKING override;
    [[nodiscard]] bool wait_for(std::chrono::milliseconds timeout) noexcept override;

private:
    std::string name_;
    sem_t* semaphore_;
    bool owner_;
};

}  // namespace vocroz::plugin_host
