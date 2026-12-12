// SPDX-License-Identifier: AGPL-3.0-only
//
// アウトオブプロセスで動かすプラグインと音声をやり取りする、共有メモリの上の受け渡し口
// （docs/adr/0063-plugin-out-of-process.md）。共有メモリの形は src/wire/isolated_block_layout.h の
// 1 か所で定義し、pa-engine と pa-plugin-host の両方で同じコードを使う（AGENTS.md 4.4）。
//
// このクラスは渡されたメモリの範囲を解釈するだけで、メモリを所有しない。読み書きは、pa-engine の
// 側が IsolatedPluginProcessor、ホストの側が IsolatedBlockServer で行う。
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "vocroz/audio_core/constants.h"
#include "vocroz/common/result.h"

namespace vocroz::plugin_host {

namespace wire {
struct IsolatedBlockHeader;
struct IsolatedBlockSlot;
}  // namespace wire

/// 1 回の依頼で運ぶチャンネル数の上限。プラグインノードの入出力は 0〜2 チャンネル（ADR-0024）。
inline constexpr std::size_t kIsolatedMaxChannels = 2;

/// 1 回の依頼で運ぶサンプル数の上限。グラフはブロックを kBlockSize 以下に分けて処理する。
inline constexpr std::size_t kIsolatedMaxFrames = audio_core::kBlockSize;

/// 1 回の依頼で運ぶ MIDI イベントの上限。インプロセスの処理と同じ件数にし（Panic が数系統重なっても
/// 収まる）、実行モードで落とすイベントが変わらないようにする。1 件 8 バイトで 64 KiB。
inline constexpr std::size_t kIsolatedMaxMidiEvents = 8192;

/// 共有メモリの形の版。形を変えたら上げる。pa-engine と pa-plugin-host は同じフォルダから
/// 起動するので普通は一致するが、食い違ったらホストがつながない。
inline constexpr std::uint32_t kIsolatedLayoutVersion = 1;

/// 受け渡し口を置けないか、つなげない理由。
enum class IsolatedBlockError {
    kTooSmall,      ///< メモリの範囲が形に足りない
    kMisaligned,    ///< メモリの先頭がキャッシュラインの境界にない
    kIncompatible,  ///< 見出しの印、版、大きさが、このビルドの形と違う
};

/// 共有メモリの上の受け渡し口。メモリを所有しない、コピーできるビュー。
/// スレッド安全性: create() と attach() はオーディオスレッド外で呼ぶ。ビューのコピーは自由。
class IsolatedBlockChannel {
public:
    /// 受け渡し口に要るメモリのバイト数を返す。
    /// @return 見出しとスロット 1 つの大きさ
    [[nodiscard]] static std::size_t required_bytes() noexcept;

    /// メモリの範囲に受け渡し口を作る（pa-engine 側）。範囲全体に書き込んでページを確定させるので、
    /// この後オーディオスレッドが書くときにページフォールトの処理を待たない。
    /// @param memory 共有メモリの範囲（64 バイト境界から required_bytes() 以上）
    /// @return 受け渡し口。範囲が足りなければ kTooSmall、境界が合わなければ kMisaligned
    /// スレッド安全性: コントロールスレッドから呼ぶ。ホストがつながる前に呼ぶ。
    [[nodiscard]] static common::Result<IsolatedBlockChannel, IsolatedBlockError> create(
        std::span<std::byte> memory) noexcept;

    /// 作られた受け渡し口につなぐ（ホスト側）。メモリの中身は別のプロセスが書いたものなので、
    /// 見出しの印、版、大きさを確かめる。
    /// @param memory 共有メモリの範囲
    /// @return 受け渡し口。範囲が足りなければ kTooSmall、境界が合わなければ kMisaligned、
    ///         見出しがこのビルドの形と違えば kIncompatible
    /// スレッド安全性: どのスレッドからも呼び出し可能。
    [[nodiscard]] static common::Result<IsolatedBlockChannel, IsolatedBlockError> attach(
        std::span<std::byte> memory) noexcept;

private:
    friend class IsolatedPluginProcessor;
    friend class IsolatedBlockServer;

    IsolatedBlockChannel(wire::IsolatedBlockHeader* header, wire::IsolatedBlockSlot* slot) noexcept
        : header_(header), slot_(slot) {}

    wire::IsolatedBlockHeader* header_;
    wire::IsolatedBlockSlot* slot_;
};

}  // namespace vocroz::plugin_host
