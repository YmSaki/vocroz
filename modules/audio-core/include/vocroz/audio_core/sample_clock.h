// SPDX-License-Identifier: AGPL-3.0-only
//
// エンジンのサンプルクロックの値型。
// サンプルクロックは、Mixer が起動から出力した累計フレーム数（48 kHz、64 ビット）で、映像と
// 音声の共通の時間軸にする（docs/adr/0046-video-architecture.md）。64 ビットなので、48 kHz で
// 数百万年は桁あふれしない。
#pragma once

#include <cstdint>
#include <optional>

namespace vocroz::audio_core {

/// サンプル位置と高分解能カウンター（PerformanceCounter）の値の組。
/// Mixer がコールバックの先頭で読む。映像のプロセスはこの組を集めて、カウンターの値から
/// サンプル位置への写像を求める。
struct SampleClockAnchor {
    /// コールバックの先頭で出すサンプルの位置。
    std::uint64_t sample_position = 0;
    /// そのときのカウンターの値。
    std::int64_t counter = 0;
    friend bool operator==(const SampleClockAnchor&, const SampleClockAnchor&) = default;
};

/// ストリームタップが渡す 1 ブロックの時刻。
struct StreamBlockTiming {
    /// ブロックの先頭のサンプル位置（エンジンのサンプルクロック）。
    std::uint64_t first_sample = 0;
    /// このブロックを含むコールバックの先頭の、サンプル位置とカウンターの組。
    /// カウンターを渡さない構成の Mixer では std::nullopt。
    std::optional<SampleClockAnchor> anchor;
};

}  // namespace vocroz::audio_core
