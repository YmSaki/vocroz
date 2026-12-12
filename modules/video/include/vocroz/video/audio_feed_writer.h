// SPDX-License-Identifier: AGPL-3.0-only
//
// AudioFeedRing の書き手（pa-engine のオーディオスレッド）。
// ストリームタップ（audio_core::TimedAudioStreamSink）として音声グラフにつなぎ、ブロックを
// サンプル位置付きでリングに書く。読み手（pa-video）が遅れているか、止まっているか、落ちていて
// 空きがなければ、そのブロックを捨てて数える。オーディオスレッドは待たない
// （docs/adr/0046-video-architecture.md）。
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

#include "vocroz/audio_core/ports/timed_audio_stream_sink.h"
#include "vocroz/audio_core/realtime.h"
#include "vocroz/audio_core/sample_clock.h"
#include "vocroz/video/audio_feed_ring.h"

namespace vocroz::video {

/// リングの書き手。
/// スレッド安全性: 構築と破棄はオーディオスレッド外で行う（グラフの差し替えで外れる）。
/// push_stereo() はオーディオスレッドからだけ呼ぶ。1 つのリングに書き手は 1 つだけ置く。
class AudioFeedWriter final : public audio_core::TimedAudioStreamSink {
public:
    /// @param ring         書き込むリング（AudioFeedRing::create() で作ったもの）
    /// @param memory_owner リングのメモリ（共有メモリのマッピング）を持つオブジェクト。
    ///                     書き手が生きている間マッピングを外さないために持つ。null でもよい
    AudioFeedWriter(AudioFeedRing ring, std::shared_ptr<const void> memory_owner) noexcept;

    /// 1 ブロックをリングに書く。空きがなければ捨てて、捨てた数を数える。
    /// timing.anchor があり、前に書いた組と違えば、ヘッダーの組をシーケンスロックで書き換える。
    /// kAudioFeedFramesPerSlot を超えるぶんは捨てる（グラフは kBlockSize 以下で渡す）。
    /// エラー時の振る舞い: 例外を送出しない。
    /// スレッド安全性: オーディオスレッドから呼び出し可能。
    void push_stereo(const audio_core::StreamBlockTiming& timing, std::span<const float> left,
                     std::span<const float> right) noexcept VOCROZ_NONBLOCKING override;

private:
    void publish_anchor(const audio_core::SampleClockAnchor& anchor) noexcept VOCROZ_NONBLOCKING;

    AudioFeedRing ring_;
    std::shared_ptr<const void> memory_owner_;
    // 書き込み位置とシーケンスは自分で持つ。共有メモリの値は読み手のプロセスも書けるので、
    // 書き手の振る舞いを読み手に左右させないため。
    std::uint64_t write_index_;
    std::uint64_t anchor_sequence_;
    std::optional<audio_core::SampleClockAnchor> last_anchor_;
};

}  // namespace vocroz::video
