// SPDX-License-Identifier: AGPL-3.0-only
//
// QueryPerformanceCounter による audio_core::PerformanceCounter の実装。
// QPC はシステム全体で共通の値なので、pa-engine のオーディオスレッドで読んだ値と、pa-video で
// 読んだ値をそのまま比べられる（docs/adr/0046-video-architecture.md）。
#pragma once

#include <cstdint>

#include "vocroz/audio_core/ports/performance_counter.h"

namespace vocroz::engine::win {

/// QueryPerformanceCounter の値を返すカウンター。
/// スレッド安全性: どのスレッドからも同時に呼び出し可能。
class QpcPerformanceCounter final : public audio_core::PerformanceCounter {
public:
    /// 1 秒あたりの刻みの数を読んでおく（起動中は変わらない）。
    QpcPerformanceCounter() noexcept;

    /// QueryPerformanceCounter はユーザーモードで TSC を読むだけで、待たない。
    /// Windows XP 以降は失敗しない（Microsoft のドキュメント）。
    [[nodiscard]] std::int64_t now() const noexcept VOCROZ_NONBLOCKING override;
    [[nodiscard]] std::int64_t frequency() const noexcept override;

private:
    std::int64_t frequency_;
};

}  // namespace vocroz::engine::win
