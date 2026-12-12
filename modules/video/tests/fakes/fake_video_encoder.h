// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の VideoEncoder。渡したフレームをすぐに 1 枚の圧縮フレームとして返す（遅れなし）。
#pragma once

#include <cstdint>
#include <vector>

#include "vocroz/video/ports/video_encoder.h"

namespace vocroz::video {

/// 最初のフレームと、request_idr() の後のフレームを IDR にする。
class FakeVideoEncoder final : public VideoEncoder {
public:
    [[nodiscard]] common::Result<std::vector<EncodedVideoFrame>, VideoIoError> encode(
        const FrameRef& /*frame*/, std::int64_t timestamp) override {
        timestamps.push_back(timestamp);
        EncodedVideoFrame out;
        out.data = {0x00, 0x00, 0x00, 0x01};
        out.timestamp = timestamp;
        out.idr = idr_requested_;
        idr_requested_ = false;
        return std::vector<EncodedVideoFrame>{out};
    }

    void request_idr() override {
        idr_requested_ = true;
    }

    /// 渡されたタイムスタンプ（渡された順）。
    std::vector<std::int64_t> timestamps;

private:
    bool idr_requested_ = true;
};

}  // namespace vocroz::video
