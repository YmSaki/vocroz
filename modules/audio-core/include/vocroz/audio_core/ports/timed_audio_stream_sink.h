// SPDX-License-Identifier: AGPL-3.0-only
//
// ストリームタップが、ステレオのサンプルをエンジンのサンプル位置付きで渡す先のポート。
// 映像のプロセスへ録画と外部出力の音声を渡す video::AudioFeedWriter が実装する
// （docs/adr/0046-video-architecture.md）。映像のフレームを音声の時間軸に合わせるには、
// 受け手が各ブロックのサンプル位置を知る必要がある。既存の AudioStreamSink（SRTP 外部出力）は
// 位置を使わないので変えず、位置付きの受け取り先をこのポートで分ける。
#pragma once

#include <span>

#include "vocroz/audio_core/realtime.h"
#include "vocroz/audio_core/sample_clock.h"

namespace vocroz::audio_core {

/// サンプル位置付きのステレオの音声の受け取り先。
/// グラフ（GraphDescription）に std::shared_ptr で渡す。古いグラフはオーディオスレッド外で
/// 破棄されるので、受け取り先の最後の参照もオーディオスレッド外で外れる。
class TimedAudioStreamSink {
public:
    virtual ~TimedAudioStreamSink() = default;

    /// 1 ブロックぶんのステレオのサンプルを受け取る。ブロックは途切れずに順に渡す。
    /// @param timing ブロックの先頭のサンプル位置と、コールバックの先頭のカウンターの組
    /// @param left   L チャンネルのサンプル（kBlockSize 以下）。サンプルレートは kSampleRate。
    ///               呼び出しの間だけ有効
    /// @param right  R チャンネルのサンプル。left と同じ長さ
    /// エラー時の振る舞い: 例外を送出しない。受け取れないサンプルは実装が捨てる。
    /// スレッド安全性: オーディオスレッドから呼び出し可能。実装は第 9 節のリアルタイム制約に従う。
    virtual void push_stereo(const StreamBlockTiming& timing, std::span<const float> left,
                             std::span<const float> right) noexcept VOCROZ_NONBLOCKING = 0;
};

}  // namespace vocroz::audio_core
