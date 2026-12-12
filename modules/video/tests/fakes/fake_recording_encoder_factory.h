// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の RecordingEncoderFactory。FakeVideoEncoder と FakeAudioEncoder を作り、テストから
// 最後に作ったものを触れるようにする。
#pragma once

#include <memory>
#include <optional>

#include "vocroz/video/ports/recording_encoder_factory.h"

#include "fakes/fake_audio_encoder.h"
#include "fakes/fake_video_encoder.h"

namespace vocroz::video {

/// エンコーダーの作成。作ったエンコーダーは録画が持ち、ここは参照だけを持つ。
class FakeRecordingEncoderFactory final : public RecordingEncoderFactory {
public:
    [[nodiscard]] common::Result<std::unique_ptr<VideoEncoder>, VideoIoError> create_video_encoder(
        const VideoCanvas& canvas, std::uint32_t bitrate) override {
        if (video_error) {
            return common::make_unexpected(*video_error);
        }
        last_canvas = canvas;
        last_video_bitrate = bitrate;
        ++video_created;
        auto encoder = std::make_unique<FakeVideoEncoder>();
        encoder->timestamp_log = &video_timestamps;
        video = encoder.get();
        return std::unique_ptr<VideoEncoder>(std::move(encoder));
    }

    [[nodiscard]] common::Result<std::unique_ptr<AudioEncoder>, VideoIoError> create_audio_encoder(
        std::uint32_t bitrate) override {
        if (audio_error) {
            return common::make_unexpected(*audio_error);
        }
        last_audio_bitrate = bitrate;
        auto encoder = std::make_unique<FakeAudioEncoder>();
        encoder->priming = priming;
        audio = encoder.get();
        return std::unique_ptr<AudioEncoder>(std::move(encoder));
    }

    /// 作るときに返す失敗。
    std::optional<VideoIoError> video_error;
    std::optional<VideoIoError> audio_error;
    /// 作る音声のエンコーダーの先頭の遅れ。
    std::uint32_t priming = 0;
    /// 作ったすべての映像のエンコーダーに渡されたタイムスタンプ（渡された順）。
    std::vector<std::int64_t> video_timestamps;
    /// 最後に作ったエンコーダー（録画が破棄したら使わない）。
    FakeVideoEncoder* video = nullptr;
    FakeAudioEncoder* audio = nullptr;
    std::optional<VideoCanvas> last_canvas;
    std::uint32_t last_video_bitrate = 0;
    std::uint32_t last_audio_bitrate = 0;
    /// 作った映像のエンコーダーの数。
    int video_created = 0;
};

}  // namespace vocroz::video
