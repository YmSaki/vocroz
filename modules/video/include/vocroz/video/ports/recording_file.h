// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のバイト列を書き出すポート。video-io の Win32RecordingFile が実装する
// （docs/adr/0046-video-architecture.md の「コンテナと異常終了からの復旧」）。
// 書き出しは OS に渡すまでにし、フラグメントごとにディスクと同期しない。プロセスの異常終了で
// 失うのは OS に渡していない分だけで、OS に渡した分はプロセスが落ちても書かれるため。
// 異常終了からの復旧では、書きかけのファイルを開き直して読み、切り詰める。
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
    /// @return 書けなければ kWriteFailed、ディスクの空きが下限を下回ったら kDiskFull
    ///         （どちらもそこまでに書いた部分は残る）
    /// スレッド安全性: pa-video の録画の書き出しスレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<void, VideoIoError> write(
        std::span<const std::uint8_t> bytes) = 0;

    /// 今の大きさ（バイト）。
    /// @return 調べられなければ kWriteFailed
    /// スレッド安全性: pa-video の録画の書き出しスレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<std::uint64_t, VideoIoError> size() = 0;

    /// offset から out の大きさだけ読む（復旧で、ボックスの境界を探す）。
    /// @return 読めなければ kWriteFailed
    /// スレッド安全性: pa-video の録画の書き出しスレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<void, VideoIoError> read(std::uint64_t offset,
                                                                  std::span<std::uint8_t> out) = 0;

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
