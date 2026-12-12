// SPDX-License-Identifier: AGPL-3.0-only
//
// 鍵交換を終えたが、参加の申請も再接続の申請もまだ届いていない接続（未申請の接続）の記録。
// 親機の静的公開鍵を知っていれば誰でも鍵交換までは済ませられるので、申請をしないままキープアライブ
// だけを続ける接続で接続の枠を埋め、正規の出演者の参加を妨げることができてしまう（Issue #187）。
// それを防ぐため、未申請の接続に申請までの期限と、承認待ちとは別の数の上限を設ける
// （docs/adr/0055-unrequested-peer-limits.md）。
// 申請が届いた接続は承認待ちの上限（kMaxPendingParticipants）と承認の判断に任せるので、ここでは
// 扱わない。時刻は呼び出し側が渡し、副作用（接続を閉じること）も呼び出し側が行う。
#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include "vocroz/common/ports/clock.h"
#include "vocroz/session/identifiers.h"

namespace vocroz::session {

/// 未申請の接続の、申請までの期限と数の上限の規則。
/// スレッド安全性: コントロールスレッドからだけ使う。
class UnrequestedPeerBook {
public:
    using TimePoint = common::Clock::TimePoint;

    /// 鍵交換を終えた新しい接続を記録する。
    /// 未申請の接続が上限を超えたら、いちばん古いものを記録から外して返す。古いほうを閉じるのは、
    /// 申請をしない接続が枠を占め続けても、新しく来た正規の子機が申請を送るまでの間（往復 1
    /// 回程度）
    /// は枠に残れるようにするため。新しいほうを断ると、期限ごとに張り直す相手に枠を取られ続ける。
    /// @param peer 接続
    /// @param now  現在時刻
    /// @return 閉じるべき接続（上限を超えなければ std::nullopt）
    [[nodiscard]] std::optional<PeerHandle> on_connected(PeerHandle peer, TimePoint now);

    /// 接続を記録から外す。申請が届いた、または接続が閉じたときに呼ぶ。記録にない接続なら何もしない。
    /// @param peer 接続
    void forget(PeerHandle peer);

    /// 申請までの期限が来た接続を記録から外して返す。
    /// @param now 現在時刻
    /// @return 閉じるべき接続（古い順）
    [[nodiscard]] std::vector<PeerHandle> take_expired(TimePoint now);

    /// 記録している未申請の接続の数。
    [[nodiscard]] std::size_t size() const noexcept {
        return entries_.size();
    }

private:
    struct Entry {
        PeerHandle peer = 0;
        TimePoint connected_at;
    };

    // 鍵交換を終えた順。時計は単調増加なので、期限も同じ順に来る。
    std::vector<Entry> entries_;
};

}  // namespace vocroz::session
