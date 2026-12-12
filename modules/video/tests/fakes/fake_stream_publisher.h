// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の StreamPublisher。送ったバイト数を数え、バッファがいっぱいの状態を模擬できる。
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "vocroz/video/ports/stream_publisher.h"

namespace vocroz::video {

/// buffer_full の間は kBufferFull を返す。
class FakeStreamPublisher final : public StreamPublisher {
public:
    [[nodiscard]] common::Result<void, VideoIoError> send(
        std::span<const std::uint8_t> packets) override {
        if (buffer_full) {
            return common::make_unexpected(VideoIoError::kBufferFull);
        }
        sent_bytes += packets.size();
        return {};
    }

    bool buffer_full = false;
    std::size_t sent_bytes = 0;
};

}  // namespace vocroz::video
