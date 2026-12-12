// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のバイト列を書き出すポート。video-io の Win32RecordingFile が実装する
// （docs/adr/0046-video-architecture.md の「コンテナと異常終了からの復旧」）。
// 書き出しは OS に渡すまでにし、フラグメントごとにディスクと同期しない。
#pragma once

#include <cstdint>
#include <span>

#include "vocroz/common/result.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video {

/// 録画ファイル 1 つ。
class RecordingFile {
public:
    virtual ~RecordingFile() = default;

    /// 末尾に書き足す。
    /// @return 書けなければ kWriteFailed（そこまでに書いた部分は残る）
    /// スレッド安全性: pa-video の録画の書き出しスレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<void, VideoIoError> write(
        std::span<const std::uint8_t> bytes) = 0;

    /// 長さを size バイトに切り詰める（復旧で、最後の完全なフラグメントの後ろを捨てる）。
    /// @return 切り詰められなければ kWriteFailed
    /// スレッド安全性: pa-video の録画の書き出しスレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<void, VideoIoError> truncate(std::uint64_t size) = 0;

    /// 閉じる。以後は書かない。
    /// @return 閉じられなければ kWriteFailed
    /// スレッド安全性: pa-video の録画の書き出しスレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<void, VideoIoError> close() = 0;
};

}  // namespace vocroz::video
