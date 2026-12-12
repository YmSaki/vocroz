// SPDX-License-Identifier: AGPL-3.0-only
//
// WallClock ポートの実装。std::chrono::system_clock をそのまま返す。
// OS の API を直接呼ばず、標準ライブラリだけで書けるので、アダプターのモジュールではなく
// ポートと同じ update に置く（common の SteadyClock と同じ考え方）。
#pragma once

#include <chrono>

#include "vocroz/update/ports/wall_clock.h"

namespace vocroz::update {

/// std::chrono::system_clock による WallClock。
/// スレッド安全性: 状態を持たないので、どのスレッドからも同時に呼び出し可能。
class SystemWallClock final : public ports::WallClock {
public:
    /// 現在の日時を返す。
    /// @return system_clock の現在時刻
    [[nodiscard]] TimePoint now() const noexcept override {
        return std::chrono::system_clock::now();
    }
};

}  // namespace vocroz::update
