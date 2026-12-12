// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video へ録画と外部出力の音声を渡す共有メモリ（docs/adr/0046-video-architecture.md）。
// 名前のないファイルマッピングを作る。pa-video には、起動のたびに継承できる複製を作り、それだけを
// 継承させて渡す（Win32VideoProcessLauncher）。名前を付けないのは、ほかのプロセスが同じ名前の
// マッピングを先に作ったり開いたりできないようにするため。元のハンドルを継承できない形で持つのは、
// pa-engine が起動するほかの子プロセス（プラグインのスキャン用ヘルパー）に渡さないため。
// レイアウト（ヘッダーとスロット）は video::AudioFeedRing が決める。
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace vocroz::engine::win {

/// 継承できる名前のない共有メモリと、そのビュー。破棄でビューとハンドルを閉じる。
/// スレッド安全性: 作成と破棄はコントロールスレッドで行う。memory() の範囲の読み書きは、
/// 範囲の中身の約束（AudioFeedRing）に従う。
class Win32SharedMemory {
public:
    /// 共有メモリを作り、このプロセスにマップする。
    /// @param bytes 大きさ
    /// @return 共有メモリ。作れなければ null
    [[nodiscard]] static std::shared_ptr<Win32SharedMemory> create(std::size_t bytes);

    Win32SharedMemory(const Win32SharedMemory&) = delete;
    Win32SharedMemory& operator=(const Win32SharedMemory&) = delete;
    ~Win32SharedMemory();

    /// マップした範囲（ページの境界から始まる）。
    [[nodiscard]] std::span<std::byte> memory() const noexcept {
        return {view_, bytes_};
    }

    /// マッピングのハンドル（HANDLE。継承できない）。子プロセスへは複製を渡す。
    [[nodiscard]] void* handle() const noexcept {
        return mapping_;
    }

private:
    Win32SharedMemory(void* mapping, std::byte* view, std::size_t bytes) noexcept
        : mapping_(mapping), view_(view), bytes_(bytes) {}

    // windows.h を公開しないよう HANDLE を void* で持つ。
    void* mapping_;
    std::byte* view_;
    std::size_t bytes_;
};

}  // namespace vocroz::engine::win
