// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の StreamPublisherFactory。接続の結果を決められ、作った送信の部品が送ったバイト列を
// 残す。接続した宛先も覚える。
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "vocroz/video/ports/stream_publisher_factory.h"

namespace vocroz::video {

/// 送ったバイト列を共有の記録に残す送信の部品。
class RecordingStreamPublisher final : public StreamPublisher {
public:
    /// 送信の部品と、テストが見る記録の間で共有する値。
    struct Shared {
        std::vector<std::uint8_t> sent;
        /// 次の送信で返す失敗（1 回だけ）。
        std::optional<VideoIoError> next_error;
        /// 作った部品のうち、まだ破棄されていないものの数。
        int alive = 0;
    };

    explicit RecordingStreamPublisher(Shared& shared) : shared_(shared) {
        ++shared_.alive;
    }
    ~RecordingStreamPublisher() override {
        --shared_.alive;
    }
    RecordingStreamPublisher(const RecordingStreamPublisher&) = delete;
    RecordingStreamPublisher& operator=(const RecordingStreamPublisher&) = delete;

    [[nodiscard]] common::Result<void, VideoIoError> send(
        std::span<const std::uint8_t> packets) override {
        if (shared_.next_error) {
            const auto error = *shared_.next_error;
            shared_.next_error.reset();
            return common::make_unexpected(error);
        }
        shared_.sent.insert(shared_.sent.end(), packets.begin(), packets.end());
        return {};
    }

private:
    Shared& shared_;
};

/// connect_error があれば接続に失敗する。
class FakeStreamPublisherFactory final : public StreamPublisherFactory {
public:
    [[nodiscard]] common::Result<std::unique_ptr<StreamPublisher>, StreamFailure> connect(
        const StreamTarget& target) override {
        ++connects;
        last_target = target;
        if (connect_error) {
            return common::make_unexpected(*connect_error);
        }
        return std::unique_ptr<StreamPublisher>(std::make_unique<RecordingStreamPublisher>(shared));
    }

    std::optional<StreamFailure> connect_error;
    std::optional<StreamTarget> last_target;
    int connects = 0;
    RecordingStreamPublisher::Shared shared;
};

}  // namespace vocroz::video
