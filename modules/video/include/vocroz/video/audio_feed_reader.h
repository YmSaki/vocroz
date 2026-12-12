// SPDX-License-Identifier: AGPL-3.0-only
//
// AudioFeedRing の読み手（pa-video）。
// pa-video のエンコードスレッドが数 ms ごとにブロックを読み、サンプル位置とカウンターの組を
// 読む（docs/adr/0046-video-architecture.md）。共有メモリの中身は別のプロセスが書いたものなので、
// 位置とフレーム数は範囲を確かめてから使う。
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include "vocroz/audio_core/sample_clock.h"
#include "vocroz/video/audio_feed_ring.h"

namespace vocroz::video {

/// 読み出した 1 ブロックの情報。
struct AudioFeedBlock {
    /// ブロックの先頭のサンプル位置（エンジンのサンプルクロック）。前のブロックの続きでなければ、
    /// 間のブロックは書き手が捨てた（録画ではその区間を無音で埋める）。
    std::uint64_t first_sample = 0;
    /// 読み出したフレーム数（kAudioFeedFramesPerSlot 以下）。
    std::size_t frames = 0;
};

/// リングの読み手。
/// スレッド安全性: 1 つのスレッドからだけ使う。1 つのリングに読み手は 1 つだけ置く。
class AudioFeedReader {
public:
    /// つないだ時点で書かれていたブロックは読まずに飛ばす。前の pa-video が読み残したものは、
    /// 古すぎて録画に使えないため。
    /// @param ring 読むリング（AudioFeedRing::attach() でつないだもの）
    explicit AudioFeedReader(AudioFeedRing ring) noexcept;

    /// 次のブロックを読み、スロットを空ける。
    /// @param left  L チャンネルの書き込み先（kAudioFeedFramesPerSlot 以上）
    /// @param right R チャンネルの書き込み先（kAudioFeedFramesPerSlot 以上）
    /// @return 読んだブロック。読むブロックがなければ std::nullopt。書き込み位置が読み手の位置と
    ///         矛盾していれば（書き手のプロセスのメモリの破損など）、書き込み位置まで飛ばして
    ///         std::nullopt を返す。書き込み先が短ければ読まずに std::nullopt を返す
    [[nodiscard]] std::optional<AudioFeedBlock> read(std::span<float> left,
                                                     std::span<float> right) noexcept;

    /// 書き込み済みのブロックを読まずに飛ばす。
    void skip_to_latest() noexcept;

    /// 書き手が最後に書いた、サンプル位置とカウンターの組を読む。
    /// @return 組。まだ書かれていないか、書き換えの途中で読めなかったら std::nullopt
    [[nodiscard]] std::optional<audio_core::SampleClockAnchor> read_anchor() const noexcept;

    /// 書き手が空きがなくて捨てたブロックの累計。
    [[nodiscard]] std::uint64_t dropped_blocks() const noexcept;

private:
    AudioFeedRing ring_;
    std::uint64_t read_index_;
};

}  // namespace vocroz::video
