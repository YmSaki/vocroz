// SPDX-License-Identifier: AGPL-3.0-only
//
// 外部出力の受信側に接続し、送信の部品（StreamPublisher）を作るポート。video-io の
// SrtStreamPublisherFactory が libsrt で実装する（docs/adr/0046-video-architecture.md の
// 「外部出力」）。宛先の passphrase は必須で、平文で送る部品は作れない。
#pragma once

#include <memory>

#include "vocroz/common/result.h"
#include "vocroz/video/ports/stream_publisher.h"
#include "vocroz/video/stream_output.h"

namespace vocroz::video {

/// 外部出力の接続。
class StreamPublisherFactory {
public:
    virtual ~StreamPublisherFactory() = default;

    /// 受信側に SRT の caller として接続する。接続が確立するか、失敗が分かるまで待つ（上限は
    /// 実装が決める数秒）。
    /// @param target 宛先（is_valid_stream_target() を満たす）
    /// @return 送信の部品。ホスト名を解決できなければ kResolveFailed、応答がなければ
    ///         kConnectFailed、受信側に断られたら kRejected
    /// スレッド安全性: pa-video の外部出力の送信スレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<std::unique_ptr<StreamPublisher>, StreamFailure> connect(
        const StreamTarget& target) = 0;
};

}  // namespace vocroz::video
