// SPDX-License-Identifier: AGPL-3.0-only
//
// 現在の UTC の日時（壁時計）を取得するポート。更新マニフェストの有効期限の判定に使う。
// common の Clock は経過時間を測るための単調増加の時刻で、日時の基準を持たないため、
// 「ある日時を過ぎたか」の判定には使えない。使うのは update だけなので、ここに置く
// （docs/adr/0057-update-manifest-expiry.md）。
#pragma once

#include <chrono>

namespace vocroz::update::ports {

/// 壁時計。利用者や NTP の補正で前後に動くことがある。
class WallClock {
public:
    /// 時刻の型。std::chrono::system_clock と同じ基準（UNIX 時間、UTC）を使う。
    using TimePoint = std::chrono::system_clock::time_point;

    virtual ~WallClock() = default;

    /// 現在の UTC の日時を返す。
    /// @return 現在の日時
    /// スレッド安全性: どのスレッドからも同時に呼び出し可能。実装はブロックしない。
    [[nodiscard]] virtual TimePoint now() const noexcept = 0;
};

}  // namespace vocroz::update::ports
