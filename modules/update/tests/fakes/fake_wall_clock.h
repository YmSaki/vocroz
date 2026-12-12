// SPDX-License-Identifier: AGPL-3.0-only
//
// WallClock のフェイク。テストが日時を直接決めるので、有効期限の境目を決定的に確かめられる。
#pragma once

#include "vocroz/update/ports/wall_clock.h"

namespace vocroz::update::fakes {

class FakeWallClock final : public ports::WallClock {
public:
    [[nodiscard]] TimePoint now() const noexcept override {
        return current;
    }

    TimePoint current{};
};

}  // namespace vocroz::update::fakes
