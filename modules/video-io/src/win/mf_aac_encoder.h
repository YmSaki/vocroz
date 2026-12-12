// SPDX-License-Identifier: AGPL-3.0-only
//
// Media Foundation の AAC エンコーダー（Windows に付属する AAC-LC の MFT）で、録画と外部出力の
// 音声を AAC にする（docs/adr/0046-video-architecture.md の「エンコーダー」）。
// 入力は 48 kHz、ステレオの float で、MFT の入力の形式（16 ビットの PCM）に直して渡す。
// 出力は ADTS のヘッダーのない AAC のフレーム（1024 サンプル）で、fragmented MP4 にそのまま入る。
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include <mftransform.h>
#include <winrt/base.h>

#include "vocroz/common/result.h"
#include "vocroz/video/ports/audio_encoder.h"
#include "vocroz/video/video_io_error.h"

#include "win/mf_transform_utils.h"

namespace vocroz::video_io {

/// AAC-LC のエンコーダー。
/// スレッド安全性: 作ったスレッド（エンコードスレッド）からだけ使う。
class MfAacEncoder final : public video::AudioEncoder {
public:
    /// エンコーダーを作る。
    /// @param bitrate 求めるビットレート（bps）。Windows の AAC エンコーダーが選べる値のうち、
    ///                これを超えない最も高いものにする（選べる上限は 192 kbps）
    /// @return エンコーダー。Media Foundation か AAC のエンコーダーがなければ kUnsupported、
    ///         形式を設定できなければ kEncodeFailed
    /// スレッド安全性: COM を初期化したスレッドから呼ぶ。
    [[nodiscard]] static common::Result<std::unique_ptr<MfAacEncoder>, video::VideoIoError> create(
        std::uint32_t bitrate);

    MfAacEncoder(std::unique_ptr<MfRuntime> runtime, winrt::com_ptr<IMFTransform> transform,
                 std::uint32_t bitrate);
    ~MfAacEncoder() override;
    MfAacEncoder(const MfAacEncoder&) = delete;
    MfAacEncoder& operator=(const MfAacEncoder&) = delete;

    [[nodiscard]] common::Result<std::vector<video::EncodedAudioFrame>, video::VideoIoError> encode(
        std::span<const float> interleaved, std::int64_t sample_position) override;

    [[nodiscard]] std::uint32_t priming_samples() const noexcept override;

    /// 実際に選んだビットレート（bps）。
    [[nodiscard]] std::uint32_t bitrate() const noexcept {
        return bitrate_;
    }

private:
    [[nodiscard]] common::Result<void, video::VideoIoError> drain(
        std::vector<video::EncodedAudioFrame>& out);

    std::unique_ptr<MfRuntime> runtime_;
    winrt::com_ptr<IMFTransform> transform_;
    std::uint32_t bitrate_;
    // 最初に渡したサンプルの位置。出力のフレームの位置は、ここから数えて決める。
    std::optional<std::int64_t> first_position_;
    // 取り出した AAC のフレーム数。
    std::int64_t frames_out_ = 0;
    std::vector<std::int16_t> pcm_;
};

}  // namespace vocroz::video_io
