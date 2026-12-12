// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の TimedAudioStreamSink。受け取ったブロックの時刻を固定長の領域に記録する。
// ヒープを確保しないので、RealtimeSanitizer を有効にしたテストでもそのまま使える。
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

#include "vocroz/audio_core/ports/timed_audio_stream_sink.h"

namespace vocroz::audio_core {

/// 受け取ったブロックの時刻と最後のサンプルを記録する受け取り先。容量を超えたブロックは
/// 数だけ数えて捨てる。
/// スレッド安全性: push_stereo() はオーディオスレッド（テストのスレッド）だけが呼ぶ。
class FakeTimedAudioStreamSink final : public TimedAudioStreamSink {
public:
    /// 記録できるブロックの数。
    static constexpr std::size_t kCapacity = 256;

    /// 記録した 1 ブロック。
    struct Block {
        StreamBlockTiming timing;
        std::size_t frames = 0;
        float last_left = 0.0F;
        float last_right = 0.0F;
    };

    void push_stereo(const StreamBlockTiming& timing, std::span<const float> left,
                     std::span<const float> right) noexcept VOCROZ_NONBLOCKING override {
        const std::size_t frames = std::min(left.size(), right.size());
        if (recorded_ < kCapacity) {
            Block& block = blocks_[recorded_++];
            block.timing = timing;
            block.frames = frames;
            block.last_left = frames == 0 ? 0.0F : left[frames - 1];
            block.last_right = frames == 0 ? 0.0F : right[frames - 1];
        }
        received_ += frames;
    }

    /// 記録したブロック（受け取った順）。
    [[nodiscard]] std::span<const Block> blocks() const noexcept {
        return std::span<const Block>(blocks_).first(recorded_);
    }

    /// 受け取ったフレームの総数（容量を超えて捨てたぶんを含む）。
    [[nodiscard]] std::size_t received() const noexcept {
        return received_;
    }

private:
    std::array<Block, kCapacity> blocks_{};
    std::size_t recorded_ = 0;
    std::size_t received_ = 0;
};

}  // namespace vocroz::audio_core
