// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画と外部出力の音声を AAC にするポート。video-io の MfAacEncoder が実装する
// （docs/adr/0046-video-architecture.md の「エンコーダー」）。
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video {

/// 圧縮した音声のフレーム 1 つ。
struct EncodedAudioFrame {
    std::vector<std::uint8_t> data;
    /// 復号したときの先頭のサンプルの位置（エンジンのサンプル位置、kVideoTimescale の刻み）。
    /// エンコーダーの先頭の遅れ（priming_samples()）の分だけ、渡したサンプルの位置より前になる。
    std::int64_t timestamp = 0;
    /// 復号したときのサンプル数（AAC-LC は 1024）。
    std::uint32_t duration = 0;
};

/// 音声のエンコーダー（48 kHz、ステレオ）。
class AudioEncoder {
public:
    virtual ~AudioEncoder() = default;

    /// サンプルを渡し、出てきた圧縮フレームを返す。
    /// @param interleaved     ステレオのインターリーブのサンプル
    /// @param sample_position 先頭のサンプル位置（欠けた区間は呼び出し側が無音で埋める）
    /// @return 圧縮フレーム。失敗したら kEncodeFailed
    /// スレッド安全性: pa-video のエンコードスレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<std::vector<EncodedAudioFrame>, VideoIoError> encode(
        std::span<const float> interleaved, std::int64_t sample_position) = 0;

    /// 先頭の遅れ（priming）のサンプル数。復号した音声の先頭のこの数のサンプルは、渡した音声の
    /// 前に足された無音で、録画では編集リストで飛ばす。
    /// スレッド安全性: どのスレッドからも呼び出し可能（作ったときに決まる値）。
    [[nodiscard]] virtual std::uint32_t priming_samples() const noexcept = 0;
};

}  // namespace vocroz::video
