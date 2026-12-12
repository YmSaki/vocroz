// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画と外部出力に使う音声を pa-engine から pa-video へ渡す、共有メモリ上のロックフリー SPSC
// リング（docs/adr/0046-video-architecture.md）。共有メモリのレイアウトはここ 1 か所で定義し、
// 両方のプロセスで同じコードを使う（AGENTS.md 4.4）。
//
// - 書き手は pa-engine のオーディオスレッド（AudioFeedWriter）。空きがなければブロックを捨てて
//   数え、待たない。カーネルのイベントの通知もしない。
// - 読み手は pa-video（AudioFeedReader）。数 ms ごとに読みに来る。
// - ヘッダーには、エンジンのサンプル位置と高分解能カウンターの組を、シーケンスロックで書く。
//
// マッピングを作る OS の処理は、pa-engine と pa-video のそれぞれの src/win/ にある。
// このクラスは渡されたメモリの範囲を解釈するだけで、メモリを所有しない。
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "vocroz/audio_core/constants.h"
#include "vocroz/common/result.h"

namespace vocroz::video {

namespace detail {
struct AudioFeedHeader;
struct AudioFeedSlot;
}  // namespace detail

/// リングが運ぶ音声のチャンネル数（ステレオ）。
inline constexpr std::size_t kAudioFeedChannels = 2;

/// 1 スロットに入るフレーム数。オーディオスレッドのブロック 1 つ（audio_core::kBlockSize）。
inline constexpr std::size_t kAudioFeedFramesPerSlot = audio_core::kBlockSize;

/// スロットの数。2 秒分。pa-video は 5 ms ごとに読みに来るので、エンコードが一時的に詰まっても
/// 落とさずに済み、止まったときにオーディオスレッドが書き続けるメモリは 1 MB 程度に収まる。
inline constexpr std::size_t kAudioFeedSlotCount =
    (2 * audio_core::kSampleRate + kAudioFeedFramesPerSlot - 1) / kAudioFeedFramesPerSlot;

/// レイアウトの版。レイアウトを変えたら上げる。pa-engine と pa-video は同じフォルダから
/// 起動するので普通は一致するが、食い違ったら読み手がつながない。
inline constexpr std::uint32_t kAudioFeedLayoutVersion = 1;

/// リングを置けないか、つなげない理由。
enum class AudioFeedError {
    kTooSmall,    ///< メモリの範囲がレイアウトに足りない
    kMisaligned,  ///< メモリの先頭がキャッシュラインの境界にない
    kIncompatible,  ///< ヘッダーの印、版、大きさが、このビルドのレイアウトと違う
};

/// 共有メモリの上のリング。メモリを所有しない、コピーできるビュー。
/// 読み書きは AudioFeedWriter（書き手）と AudioFeedReader（読み手）で行う。
/// スレッド安全性: create() と attach() はオーディオスレッド外で呼ぶ。ビューのコピーは自由。
class AudioFeedRing {
public:
    /// リングに要るメモリのバイト数を返す。
    /// @return ヘッダーと kAudioFeedSlotCount 個のスロットの大きさ
    [[nodiscard]] static std::size_t required_bytes() noexcept;

    /// メモリの範囲にリングを作る（pa-engine 側）。範囲全体に書き込んでページを確定させるので、
    /// この後オーディオスレッドが書くときにページフォールトの処理を待たない。
    /// @param memory 共有メモリの範囲（64 バイト境界から required_bytes() 以上）
    /// @return リング。範囲が足りなければ kTooSmall、境界が合わなければ kMisaligned
    /// スレッド安全性: コントロールスレッドから呼ぶ。読み手がつながる前に呼ぶ。
    [[nodiscard]] static common::Result<AudioFeedRing, AudioFeedError> create(
        std::span<std::byte> memory) noexcept;

    /// 作られたリングにつなぐ（pa-video 側）。メモリの中身は別のプロセスが書いたものなので、
    /// ヘッダーの印、版、スロットの大きさと数を確かめる。
    /// @param memory 共有メモリの範囲
    /// @return リング。範囲が足りなければ kTooSmall、境界が合わなければ kMisaligned、
    ///         ヘッダーがこのビルドのレイアウトと違えば kIncompatible
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] static common::Result<AudioFeedRing, AudioFeedError> attach(
        std::span<std::byte> memory) noexcept;

    /// 書き手が空きがなくて捨てたブロックの累計。
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] std::uint64_t dropped_blocks() const noexcept;

private:
    friend class AudioFeedWriter;
    friend class AudioFeedReader;

    AudioFeedRing(detail::AudioFeedHeader* header, detail::AudioFeedSlot* slots) noexcept
        : header_(header), slots_(slots) {}

    detail::AudioFeedHeader* header_;
    detail::AudioFeedSlot* slots_;
};

}  // namespace vocroz::video
