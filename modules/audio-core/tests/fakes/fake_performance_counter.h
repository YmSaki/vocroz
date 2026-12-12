// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の PerformanceCounter。テストが進めた値を返す。
// ヒープを確保しないので、RealtimeSanitizer を有効にしたテストでもそのまま使える。
#pragma once

#include <atomic>
#include <cstdint>

#include "vocroz/audio_core/ports/performance_counter.h"

namespace vocroz::audio_core {

/// テストが値を決めるカウンター。
/// スレッド安全性: どのスレッドからも同時に呼び出し可能。
class FakePerformanceCounter final : public PerformanceCounter {
public:
    /// 1 秒あたりの刻みの数。QueryPerformanceCounter のよくある値（10 MHz）にする。
    static constexpr std::int64_t kFrequency = 10'000'000;

    [[nodiscard]] std::int64_t now() const noexcept VOCROZ_NONBLOCKING override {
        return value_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] std::int64_t frequency() const noexcept override {
        return kFrequency;
    }

    /// カウンターの値を決める。
    void set(std::int64_t value) noexcept {
        value_.store(value, std::memory_order_relaxed);
    }

    /// カウンターを進める。
    void advance(std::int64_t ticks) noexcept {
        value_.fetch_add(ticks, std::memory_order_relaxed);
    }

private:
    std::atomic<std::int64_t> value_{0};
};

}  // namespace vocroz::audio_core
