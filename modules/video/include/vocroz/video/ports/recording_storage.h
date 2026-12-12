// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のファイルを作り、開き直し、録画中の目印を消すポート。video-io の
// Win32RecordingStorage が実装する（docs/adr/0046-video-architecture.md の「コンテナと異常終了
// からの復旧」）。
// 録画を始めたら、録画のファイルの隣に目印（<ファイル名>.partial）を作り、正常に閉じたら消す。
// 目印が残っていれば、そのファイルは異常終了で書きかけのまま残ったもので、次の起動時に
// 最後の完全なフラグメントの後ろを切り詰める。
// パスは pa-engine がメディアフォルダのテイクのフォルダの中に決めたもので、検証済み
// （is_valid_recording_path()）のものだけを渡す。
#pragma once

#include <memory>
#include <string>

#include "vocroz/common/result.h"
#include "vocroz/video/ports/recording_file.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video {

/// 録画のファイルの置き場所。
/// スレッド安全性: pa-video の録画の書き出しスレッドからだけ呼ぶ。
class RecordingStorage {
public:
    virtual ~RecordingStorage() = default;

    /// 目印を作ってから、録画のファイルを新しく作る（同じ名前のファイルがあれば失敗にする）。
    /// 目印を先に作るのは、ファイルを作った直後に落ちても、次の起動時に見つけられるようにするため。
    /// @param path 録画のファイルの絶対パス（UTF-8）。フォルダは pa-engine が作ってある
    /// @return ファイル。作れなければ kWriteFailed（作った目印は消す）、空きが下限を下回って
    ///         いれば kDiskFull
    [[nodiscard]] virtual common::Result<std::unique_ptr<RecordingFile>, VideoIoError> create(
        const std::string& path) = 0;

    /// 書きかけの録画のファイルを、読み書きできるように開き直す（復旧）。
    /// @param path 録画のファイルの絶対パス（UTF-8）
    /// @return ファイル。開けなければ kWriteFailed
    [[nodiscard]] virtual common::Result<std::unique_ptr<RecordingFile>, VideoIoError> open(
        const std::string& path) = 0;

    /// 目印を消す（正常に閉じたか、復旧を終えた）。目印がなければ何もしない。
    /// @param path 録画のファイルの絶対パス（UTF-8）
    /// @return 消せなければ kWriteFailed
    [[nodiscard]] virtual common::Result<void, VideoIoError> clear_marker(
        const std::string& path) = 0;
};

}  // namespace vocroz::video
