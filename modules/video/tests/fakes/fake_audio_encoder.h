// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の AudioEncoder。渡したサンプルを圧縮せずにそのまま 1 つのフレームにして返す。
// 録画のファイルから音声を読み戻せるよう、バイト列はインターリーブの float をそのまま並べたもの。
// 本物の AAC のエンコーダーと同じく、最初の呼び出しでは渡したサンプルの前に priming の数の
// 無音のフレーム（時刻は渡した位置の priming 前）を出し、出力の時間軸を priming だけ遅らせる。
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <vector>

#include "vocroz/video/ports/audio_encoder.h"

namespace vocroz::video {

/// encode() のたびに 1 つの圧縮フレームを返す。
class FakeAudioEncoder final : public AudioEncoder {
public:
    [[nodiscard]] common::Result<std::vector<EncodedAudioFrame>, VideoIoError> encode(
        std::span<const float> interleaved, std::int64_t sample_position) override {
        if (fail_with) {
            return common::make_unexpected(*fail_with);
        }
        std::vector<EncodedAudioFrame> frames;
        if (positions.empty() && priming > 0) {
            EncodedAudioFrame silence;
            silence.data.assign(std::size_t{priming} * 2 * sizeof(float), std::uint8_t{0});
            silence.timestamp = sample_position - static_cast<std::int64_t>(priming);
            silence.duration = priming;
            frames.push_back(std::move(silence));
        }
        EncodedAudioFrame out;
        out.data.resize(interleaved.size_bytes());
        std::memcpy(out.data.data(), interleaved.data(), interleaved.size_bytes());
        out.timestamp = sample_position;
        out.duration = static_cast<std::uint32_t>(interleaved.size() / 2);
        frames.push_back(std::move(out));
        positions.push_back(sample_position);
        return frames;
    }

    [[nodiscard]] std::uint32_t priming_samples() const noexcept override {
        return priming;
    }

    /// 渡された先頭のサンプル位置（渡された順）。
    std::vector<std::int64_t> positions;
    /// 先頭の遅れ。圧縮フレームの時刻はこの分だけ前にずらす。
    std::uint32_t priming = 0;
    /// encode() が返す失敗。
    std::optional<VideoIoError> fail_with;
};

}  // namespace vocroz::video
