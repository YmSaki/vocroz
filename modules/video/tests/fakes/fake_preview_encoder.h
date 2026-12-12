// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の PreviewEncoder。決まった長さのバイト列を JPEG の代わりに返す。
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "vocroz/video/ports/preview_encoder.h"

namespace vocroz::video {

/// jpeg_bytes バイトの列を返す。max_bytes を超えるなら kEncodeFailed。
class FakePreviewEncoder final : public PreviewEncoder {
public:
    [[nodiscard]] common::Result<std::vector<std::uint8_t>, VideoIoError> encode(
        const FrameRef& /*frame*/, Size size, std::size_t max_bytes) override {
        last_size = size;
        ++encoded;
        if (failure) {
            return common::make_unexpected(*failure);
        }
        if (jpeg_bytes > max_bytes) {
            return common::make_unexpected(VideoIoError::kEncodeFailed);
        }
        return std::vector<std::uint8_t>(jpeg_bytes, std::uint8_t{0xFF});
    }

    std::size_t jpeg_bytes = 1024;
    std::optional<VideoIoError> failure;
    /// encode() を呼ばれた回数。
    int encoded = 0;
    /// 最後に求められた大きさ。
    Size last_size;
};

}  // namespace vocroz::video
