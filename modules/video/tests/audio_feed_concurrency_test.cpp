// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画と外部出力の音声のリングを、書き手（オーディオスレッドの代わり）と読み手（pa-video の
// 代わり）を別のスレッドで動かして確かめる結合テスト。
// - 読み手が止まっても、書き手は待たずに書き続け、捨てた数を数える
// - 読み手が同時に読んでも、ブロックの中身が途中で書き換わらず、位置の順序が保たれる
// - 書き換え中の組を読まない（シーケンスロック）
// 書き手の関数には VOCROZ_NONBLOCKING を付けているので、RealtimeSanitizer のジョブでは
// 書き手のスレッドでのロックやヒープ確保も検出される（AGENTS.md 第 9 節）。

#include <array>
#include <atomic>
#include <chrono>
#include <thread>

#include <gtest/gtest.h>

#include "vocroz/video/audio_feed_reader.h"
#include "vocroz/video/audio_feed_ring.h"
#include "vocroz/video/audio_feed_writer.h"

#include "support/aligned_memory.h"

namespace vocroz::video {
namespace {

using audio_core::SampleClockAnchor;
using audio_core::StreamBlockTiming;
using testing::AlignedMemory;

// 10 秒分のブロック。リング（2 秒分）を何周もさせる。
constexpr std::size_t kBlocks = 10 * audio_core::kSampleRate / kAudioFeedFramesPerSlot;

// 書き手の 1 回の push_stereo() の上限の目安。実際は数 µs で終わる。CI のスレッドの
// 割り込みで誤って失敗しないよう、オーディオのコールバックの周期（数 ms）と同じ桁で緩く取る。
constexpr auto kMaxPushDuration = std::chrono::milliseconds(20);

// 書き手のスレッド。ブロックの値はサンプル位置から決め、読み手が破れを見分けられるようにする。
// 最も長くかかった 1 回の時間を返す。
std::chrono::nanoseconds run_writer(AudioFeedWriter& writer) {
    std::array<float, kAudioFeedFramesPerSlot> left{};
    std::array<float, kAudioFeedFramesPerSlot> right{};
    std::chrono::nanoseconds longest{0};
    for (std::size_t i = 0; i < kBlocks; ++i) {
        const std::uint64_t first_sample = i * kAudioFeedFramesPerSlot;
        left.fill(static_cast<float>(i));
        right.fill(-static_cast<float>(i));
        const auto started = std::chrono::steady_clock::now();
        writer.push_stereo(
            StreamBlockTiming{first_sample,
                              SampleClockAnchor{first_sample, static_cast<std::int64_t>(i) * 3}},
            left, right);
        longest = std::max(longest, std::chrono::steady_clock::now() - started);
    }
    return longest;
}

TEST(AudioFeedConcurrencyTest, WriterNeverWaitsForStalledReader) {
    AlignedMemory memory(AudioFeedRing::required_bytes());
    auto ring = AudioFeedRing::create(memory.span()).value();
    AudioFeedWriter writer(ring, nullptr);
    // pa-video がつないだ直後に止まった（ハングした）ことにする。読み手は 1 ブロックも読まない。
    AudioFeedReader stalled(AudioFeedRing::attach(memory.span()).value());

    std::chrono::nanoseconds longest{0};
    std::thread audio_thread([&] { longest = run_writer(writer); });
    audio_thread.join();

    EXPECT_LT(longest, kMaxPushDuration);
    EXPECT_EQ(stalled.dropped_blocks(), kBlocks - kAudioFeedSlotCount);
    // 組は止まった読み手とは関係なく最新に保たれる。
    const auto last = static_cast<std::uint64_t>(kBlocks - 1);
    EXPECT_EQ(stalled.read_anchor(), (SampleClockAnchor{last * kAudioFeedFramesPerSlot,
                                                        static_cast<std::int64_t>(last) * 3}));
}

TEST(AudioFeedConcurrencyTest, ConcurrentReaderSeesWholeBlocksInOrder) {
    AlignedMemory memory(AudioFeedRing::required_bytes());
    auto ring = AudioFeedRing::create(memory.span()).value();
    AudioFeedWriter writer(ring, nullptr);
    AudioFeedReader reader(AudioFeedRing::attach(memory.span()).value());

    std::atomic<bool> writer_done{false};
    std::chrono::nanoseconds longest{0};
    std::thread audio_thread([&] {
        longest = run_writer(writer);
        writer_done.store(true);
    });

    std::array<float, kAudioFeedFramesPerSlot> left{};
    std::array<float, kAudioFeedFramesPerSlot> right{};
    std::size_t received = 0;
    std::optional<std::uint64_t> previous;
    bool torn = false;
    bool out_of_order = false;
    bool anchor_mismatch = false;
    while (true) {
        const bool done = writer_done.load();
        while (const auto block = reader.read(left, right)) {
            const auto index = static_cast<float>(block->first_sample / kAudioFeedFramesPerSlot);
            torn = torn || left.front() != index || left.back() != index ||
                   right.back() != -index || block->frames != kAudioFeedFramesPerSlot;
            out_of_order = out_of_order || (previous && block->first_sample <= *previous);
            previous = block->first_sample;
            ++received;
        }
        // 組は書き手が同時に書いていても、同じ時点の 2 つの値として読める。
        if (const auto anchor = reader.read_anchor()) {
            const auto index = anchor->sample_position / kAudioFeedFramesPerSlot;
            anchor_mismatch =
                anchor_mismatch || anchor->counter != static_cast<std::int64_t>(index) * 3;
        }
        if (done) {
            break;
        }
        std::this_thread::yield();
    }
    audio_thread.join();

    EXPECT_FALSE(torn);
    EXPECT_FALSE(out_of_order);
    EXPECT_FALSE(anchor_mismatch);
    EXPECT_LT(longest, kMaxPushDuration);
    // 読んだぶんと捨てたぶんで、書いたブロックがすべて説明できる。
    EXPECT_EQ(received + reader.dropped_blocks(), kBlocks);
}

}  // namespace
}  // namespace vocroz::video
