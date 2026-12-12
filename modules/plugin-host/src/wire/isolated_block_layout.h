// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine とプラグインのホスト（pa-plugin-host）が共有するメモリの形
// （docs/adr/0063-plugin-out-of-process.md、AGENTS.md 4.4）。両方のプロセスで同じコードを使う。
//
// 受け渡しは 1 ブロックずつで、いつも高々 1 つしか依頼しない（スロットは 1 つ）。
// - pa-engine のオーディオスレッドが、入力の音声と MIDI と frames をスロットに書いてから
//   request_seq を進める（release）。
// - ホストは request_seq を読み（acquire）、スロットの音声をその場で処理し、結果の区分を書いてから
//   response_seq を同じ番号にする（release）。
// - pa-engine は次のブロックの始めに response_seq を読む（acquire）。同じ番号なら出力を読み、次の
//   依頼を書く。違えば（ホストが間に合わなかった）スロットに触れない。
// 番号の前後で読み書きする範囲が分かれるので、ロックは要らない。
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "vocroz/audio_core/constants.h"
#include "vocroz/audio_core/midi_event.h"
#include "vocroz/plugin_host/isolated_block_channel.h"

namespace vocroz::plugin_host::wire {

/// キャッシュラインの大きさ。書き手の違う値を別の行に置き、行の取り合い（false sharing）で
/// オーディオスレッドの読み書きが遅れないようにする。
inline constexpr std::size_t kCacheLine = 64;

/// 共有メモリの先頭の印（"VOCRZPLG"）。作る途中のメモリや別の用途のメモリにつながないため。
inline constexpr std::uint64_t kIsolatedBlockMagic = 0x564F43525A504C47ULL;

/// 結果の区分（response_status の値）。
inline constexpr std::uint32_t kResponseOk = 0;
inline constexpr std::uint32_t kResponseFailed = 1;

static_assert(std::atomic<std::uint64_t>::is_always_lock_free,
              "共有メモリの番号は、ロックを使わない atomic でなければならない");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "共有メモリの区分は、ロックを使わない atomic でなければならない");
static_assert(std::is_trivially_copyable_v<audio_core::MidiEvent> &&
                  sizeof(audio_core::MidiEvent) == 8,
              "MIDI イベントはそのままの形で共有メモリに置く");

/// 先頭の見出し。印と大きさは pa-engine が作るときに書き、以降は変えない。
struct alignas(kCacheLine) IsolatedBlockHeader {
    std::uint64_t magic = 0;
    std::uint32_t layout_version = 0;
    std::uint32_t sample_rate = 0;
    std::uint32_t max_frames = 0;
    std::uint32_t max_channels = 0;
    std::uint32_t max_midi_events = 0;
    std::uint32_t reserved = 0;

    /// pa-engine が書く。依頼したブロックの番号（1 から）。0 はまだ依頼がないこと。
    alignas(kCacheLine) std::atomic<std::uint64_t> request_seq{0};

    /// ホストが書く。処理を終えたブロックの番号。
    alignas(kCacheLine) std::atomic<std::uint64_t> response_seq{0};
    /// ホストが書く。response_seq のブロックの結果（kResponseOk か kResponseFailed）。
    std::atomic<std::uint32_t> response_status{kResponseOk};
};

/// 依頼 1 つ分のスロット。pa-engine が書き、ホストがその場で書き換える。
struct alignas(kCacheLine) IsolatedBlockSlot {
    /// 処理するサンプル数（1〜kIsolatedMaxFrames）。
    std::uint32_t frames = 0;
    /// midi の有効な件数（0〜kIsolatedMaxMidiEvents）。
    std::uint32_t midi_count = 0;
    /// チャンネルごとの音声（入力を書き、ホストが出力で上書きする）。
    alignas(kCacheLine) float audio[kIsolatedMaxChannels][kIsolatedMaxFrames];
    /// このブロックの MIDI イベント（sample_offset の昇順）。
    audio_core::MidiEvent midi[kIsolatedMaxMidiEvents];
};

/// スロットの位置（見出しの直後）。
inline constexpr std::size_t kSlotOffset =
    (sizeof(IsolatedBlockHeader) + kCacheLine - 1) / kCacheLine * kCacheLine;

}  // namespace vocroz::plugin_host::wire
