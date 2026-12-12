// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine から継承した共有メモリのハンドルをマップする（docs/adr/0046-video-architecture.md）。
// 大きさはマッピング自体から読む。中身の検証は video::AudioFeedRing::attach() が行う。
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace vocroz::pa_video::win {

/// 継承した共有メモリのビュー。破棄でビューとハンドルを閉じる。
/// スレッド安全性: 作成と破棄はコントロールスレッドで行う。
class Win32SharedMemoryView {
public:
    /// 継承したハンドルをマップする。
    /// @param handle --audio-feed で受け取ったハンドルの値
    /// @return ビュー。ハンドルが共有メモリでないか、マップできなければ null
    [[nodiscard]] static std::unique_ptr<Win32SharedMemoryView> open(std::uintptr_t handle);

    Win32SharedMemoryView(const Win32SharedMemoryView&) = delete;
    Win32SharedMemoryView& operator=(const Win32SharedMemoryView&) = delete;
    ~Win32SharedMemoryView();

    /// マップした範囲（ページの境界から始まる）。
    [[nodiscard]] std::span<std::byte> memory() const noexcept {
        return {view_, bytes_};
    }

private:
    Win32SharedMemoryView(void* handle, std::byte* view, std::size_t bytes) noexcept
        : handle_(handle), view_(view), bytes_(bytes) {}

    // windows.h を公開しないよう HANDLE を void* で持つ。
    void* handle_;
    std::byte* view_;
    std::size_t bytes_;
};

}  // namespace vocroz::pa_video::win
