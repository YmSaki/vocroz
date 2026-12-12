// SPDX-License-Identifier: AGPL-3.0-only
//
// 合成したフレームを縮小して JPEG にするポート。video-io の WicPreviewEncoder が実装する
// （docs/adr/0046-video-architecture.md の「Production Editor とプレビュー」）。
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/video/frame_ref.h"
#include "vocroz/video/geometry.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video {

/// プレビューの JPEG の作成。
class PreviewEncoder {
public:
    virtual ~PreviewEncoder() = default;

    /// フレームを size に縮小して JPEG にする。max_bytes を超えたら画質を下げて作り直す。
    /// @return JPEG のバイト列。max_bytes に収められなければ kEncodeFailed
    /// スレッド安全性: pa-video の合成スレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<std::vector<std::uint8_t>, VideoIoError> encode(
        const FrameRef& frame, Size size, std::size_t max_bytes) = 0;
};

}  // namespace vocroz::video
