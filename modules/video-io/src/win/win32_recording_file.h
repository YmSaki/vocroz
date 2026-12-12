// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のファイル（RecordingFile の実装。docs/adr/0046-video-architecture.md の「コンテナと異常
// 終了からの復旧」）。WriteFile で OS に渡すまでにし、断片ごとにディスクと同期しない
// （FlushFileBuffers をしない）。プロセスが落ちても、OS に渡した分は書かれるため。
// 書くたびにボリュームの空きを調べ、書いた後に下限を下回るなら書かずに kDiskFull を返す。
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>

#include <windows.h>
#include <winrt/base.h>

#include "vocroz/common/result.h"
#include "vocroz/video/ports/recording_file.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video_io {

/// 録画のファイル 1 つ。
/// スレッド安全性: 1 つのスレッド（録画の書き出しスレッド）からだけ使う。
class Win32RecordingFile final : public video::RecordingFile {
public:
    /// @param file 読み書きで開いたファイル
    /// @param path ファイルのパス（空きを調べるボリュームを決める）
    Win32RecordingFile(winrt::file_handle file, std::filesystem::path path);

    [[nodiscard]] common::Result<void, video::VideoIoError> write(
        std::span<const std::uint8_t> bytes) override;
    [[nodiscard]] common::Result<std::uint64_t, video::VideoIoError> size() override;
    [[nodiscard]] common::Result<void, video::VideoIoError> read(
        std::uint64_t offset, std::span<std::uint8_t> out) override;
    [[nodiscard]] common::Result<void, video::VideoIoError> truncate(std::uint64_t size) override;
    [[nodiscard]] common::Result<void, video::VideoIoError> close() override;

private:
    winrt::file_handle file_;
    std::filesystem::path path_;
};

/// path のあるボリュームの、このユーザーが使える空き（バイト）。調べられなければ std::nullopt。
[[nodiscard]] std::optional<std::uint64_t> free_bytes_of(const std::filesystem::path& path);

}  // namespace vocroz::video_io
