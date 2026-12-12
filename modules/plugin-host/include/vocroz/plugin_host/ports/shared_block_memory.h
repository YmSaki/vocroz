// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine とプラグインのホスト（pa-plugin-host）が共有する、名前付きの共有メモリのポート
// （docs/adr/0063-plugin-out-of-process.md）。中身の形は IsolatedBlockChannel が決め、ここは
// メモリの範囲を貸すだけにする。Windows はページファイルを裏付けにしたファイルマッピング、
// Linux の CI は POSIX の共有メモリ（shm_open）で実装する。
#pragma once

#include <cstddef>
#include <span>

namespace vocroz::plugin_host {

/// 共有メモリの範囲。破棄すると範囲の対応付けを外す。
/// スレッド安全性: bytes() はどのスレッドからも呼び出し可能。範囲の読み書きの同期は利用側が行う。
class SharedBlockMemory {
public:
    virtual ~SharedBlockMemory() = default;

    /// 対応付けた範囲を返す。先頭はページの境界にある（64 バイトの境界を満たす）。
    /// @return 範囲。このオブジェクトを破棄するまで有効
    [[nodiscard]] virtual std::span<std::byte> bytes() const noexcept = 0;
};

}  // namespace vocroz::plugin_host
