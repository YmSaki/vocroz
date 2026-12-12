// SPDX-License-Identifier: AGPL-3.0-only
//
// オーディオスレッドから読める高分解能カウンターのポート。
// エンジンのサンプルクロック（Mixer が出力した累計フレーム数）と、プロセスをまたいで同じ値を
// 読めるカウンター（Windows では QueryPerformanceCounter）の組を作るのに使う。映像のプロセスは
// この組から、自分の読んだカウンターの値をサンプル位置に写す（docs/adr/0046-video-architecture.md）。
// common::Clock（steady_clock の時刻）と分けるのは、プロセスをまたいで比べるにはカウンターの
// 生の値が要り、OS の時刻の単位への換算を挟みたくないため。
#pragma once

#include <cstdint>

#include "vocroz/audio_core/realtime.h"

namespace vocroz::audio_core {

/// 単調増加する高分解能カウンター。
/// 実装はコンポジションルートで生成し、参照で注入する（AGENTS.md 4.3）。
class PerformanceCounter {
public:
    virtual ~PerformanceCounter() = default;

    /// 今のカウンターの値を返す。前回の呼び出しより小さい値を返すことはない。
    /// @return カウンターの値（frequency() 分の 1 秒単位）
    /// エラー時の振る舞い: 例外を送出しない。
    /// スレッド安全性: オーディオスレッドを含むどのスレッドからも同時に呼び出し可能。
    [[nodiscard]] virtual std::int64_t now() const noexcept VOCROZ_NONBLOCKING = 0;

    /// カウンターの 1 秒あたりの刻みの数を返す。起動中は変わらない。
    /// @return 1 秒あたりの刻みの数（正の値）
    /// スレッド安全性: どのスレッドからも同時に呼び出し可能。
    [[nodiscard]] virtual std::int64_t frequency() const noexcept = 0;
};

}  // namespace vocroz::audio_core
