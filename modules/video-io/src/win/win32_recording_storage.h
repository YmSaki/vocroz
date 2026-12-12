// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のファイルの作成、開き直し、録画中の目印（RecordingStorage の実装。
// docs/adr/0046-video-architecture.md の「コンテナと異常終了からの復旧」）。
// 目印は録画のファイルの隣の空のファイル（<ファイル名>.partial）。
#pragma once

#include <memory>
#include <string>

#include "vocroz/common/result.h"
#include "vocroz/video/ports/recording_storage.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video_io {

/// 録画のファイルの置き場所。
/// スレッド安全性: 1 つのスレッド（録画の書き出しスレッド）からだけ使う。
class Win32RecordingStorage final : public video::RecordingStorage {
public:
    [[nodiscard]] common::Result<std::unique_ptr<video::RecordingFile>, video::VideoIoError> create(
        const std::string& path) override;
    [[nodiscard]] common::Result<std::unique_ptr<video::RecordingFile>, video::VideoIoError> open(
        const std::string& path) override;
    [[nodiscard]] common::Result<void, video::VideoIoError> clear_marker(
        const std::string& path) override;
};

}  // namespace vocroz::video_io
