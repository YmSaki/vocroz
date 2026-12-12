// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の AudioEncoder。渡したサンプルの数をバイト列の長さにして返す。
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "vocroz/video/ports/audio_encoder.h"

namespace vocroz::video {

/// encode() のたびに 1 つの圧縮フレームを返す。
class FakeAudioEncoder final : public AudioEncoder {
public:
    [[nodiscard]] common::Result<std::vector<EncodedAudioFrame>, VideoIoError> encode(
        std::span<const float> interleaved, std::int64_t sample_position) override {
        EncodedAudioFrame out;
        out.data.assign(interleaved.size(), std::uint8_t{0});
        out.timestamp = sample_position;
        positions.push_back(sample_position);
        return std::vector<EncodedAudioFrame>{out};
    }

    /// 渡された先頭のサンプル位置（渡された順）。
    std::vector<std::int64_t> positions;
};

}  // namespace vocroz::video
