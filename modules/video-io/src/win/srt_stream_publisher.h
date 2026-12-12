// SPDX-License-Identifier: AGPL-3.0-only
//
// libsrt による外部出力の接続と送信（StreamPublisherFactory と StreamPublisher の実装。
// docs/adr/0046-video-architecture.md の「外部出力」）。SRT の caller として live モードで接続し、
// AES の passphrase を必ず設定する。暗号化していない受信側には libsrt が接続を断る
// （SRTO_ENFORCEDENCRYPTION の既定）ので、平文で送る経路はない。
// passphrase と stream ID はログに出さない（stream ID に配信の鍵を入れる受信側があるため）。
#pragma once

#include <memory>

#include "vocroz/common/ports/logger.h"
#include "vocroz/common/result.h"
#include "vocroz/video/ports/stream_publisher.h"
#include "vocroz/video/ports/stream_publisher_factory.h"
#include "vocroz/video/stream_output.h"

namespace vocroz::video_io {

/// libsrt で受信側に接続する部品。libsrt の初期化（srt_startup）を生存期間の間だけ保つ。
/// スレッド安全性: 生成と破棄はコンポジションルート、connect() は外部出力の送信スレッドから呼ぶ。
class SrtStreamPublisherFactory final : public video::StreamPublisherFactory {
public:
    /// @param logger 接続の結果を記録する先（宛先の passphrase と stream ID は出さない）
    explicit SrtStreamPublisherFactory(common::Logger& logger);
    ~SrtStreamPublisherFactory() override;

    SrtStreamPublisherFactory(const SrtStreamPublisherFactory&) = delete;
    SrtStreamPublisherFactory& operator=(const SrtStreamPublisherFactory&) = delete;

    [[nodiscard]] common::Result<std::unique_ptr<video::StreamPublisher>, video::StreamFailure>
    connect(const video::StreamTarget& target) override;

private:
    common::Logger& logger_;
    bool started_ = false;
};

}  // namespace vocroz::video_io
