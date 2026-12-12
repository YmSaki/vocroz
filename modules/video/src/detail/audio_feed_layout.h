// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画と外部出力の音声のリング（AudioFeedRing）の、共有メモリの上のレイアウト。
// pa-engine と pa-video は同じ定義を使う。メモリは別のプロセスと共有するので、
// 読み書きする std::atomic はロックフリー（プロセスをまたいで使える）でなければならない。
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "vocroz/video/audio_feed_ring.h"

namespace vocroz::video::detail {

// ロックを使う std::atomic はプロセス内のロックで守られるので、別のプロセスとは同期できない。
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
static_assert(std::atomic<std::int64_t>::is_always_lock_free);

/// 書き手と読み手が別々に書く値を、同じキャッシュラインに置かないための境界。
inline constexpr std::size_t kCacheLine = 64;

/// ヘッダーの印（"VAFR"）。初期化前のメモリや、別の用途のメモリにつながないため。
inline constexpr std::uint32_t kAudioFeedMagic = 0x52464156U;

/// 共有メモリの先頭に置くヘッダー。
struct AudioFeedHeader {
    // --- 作るときに書き、以後は変えない ---
    std::uint32_t magic = 0;
    std::uint32_t layout_version = 0;
    std::uint32_t slot_count = 0;
    std::uint32_t frames_per_slot = 0;
    std::uint32_t channels = 0;
    std::uint32_t sample_rate = 0;

    // --- 書き手だけが書く ---
    /// 次に書くスロットの通し番号。スロットを書き終えてから release で進める。
    alignas(kCacheLine) std::atomic<std::uint64_t> write_index{0};
    /// 空きがなくて捨てたブロックの累計。
    std::atomic<std::uint64_t> dropped_blocks{0};

    // --- 読み手だけが書く ---
    /// 次に読むスロットの通し番号。スロットを読み終えてから release で進める。
    alignas(kCacheLine) std::atomic<std::uint64_t> read_index{0};

    // --- サンプル位置とカウンターの組（書き手だけが書く。シーケンスロック） ---
    /// 書いている間は奇数。0 はまだ書いていない。
    alignas(kCacheLine) std::atomic<std::uint64_t> anchor_sequence{0};
    std::atomic<std::uint64_t> anchor_sample{0};
    std::atomic<std::int64_t> anchor_counter{0};
};

/// 1 ブロック分のスロット。
struct alignas(kCacheLine) AudioFeedSlot {
    /// ブロックの先頭のサンプル位置（エンジンのサンプルクロック）。
    std::uint64_t first_sample = 0;
    /// 入っているフレーム数（kAudioFeedFramesPerSlot 以下）。
    std::uint32_t frames = 0;
    std::uint32_t reserved = 0;
    std::array<float, kAudioFeedFramesPerSlot> left{};
    std::array<float, kAudioFeedFramesPerSlot> right{};
};

/// スロットの並びの先頭の、ヘッダーからのオフセット。
inline constexpr std::size_t kSlotsOffset = (sizeof(AudioFeedHeader) + alignof(AudioFeedSlot) - 1) /
                                            alignof(AudioFeedSlot) * alignof(AudioFeedSlot);

}  // namespace vocroz::video::detail
