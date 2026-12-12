// SPDX-License-Identifier: AGPL-3.0-only
//
// UnrequestedPeerBook の実装。

#include "unrequested_peer_book.h"

#include <algorithm>

#include "session_constants.h"

namespace vocroz::session {

std::optional<PeerHandle> UnrequestedPeerBook::on_connected(PeerHandle peer, TimePoint now) {
    entries_.push_back(Entry{.peer = peer, .connected_at = now});
    if (entries_.size() <= kMaxUnrequestedPeers) {
        return std::nullopt;
    }
    const PeerHandle oldest = entries_.front().peer;
    entries_.erase(entries_.begin());
    return oldest;
}

void UnrequestedPeerBook::forget(PeerHandle peer) {
    std::erase_if(entries_, [peer](const Entry& entry) { return entry.peer == peer; });
}

std::vector<PeerHandle> UnrequestedPeerBook::take_expired(TimePoint now) {
    std::vector<PeerHandle> expired;
    const auto first_alive = std::find_if(
        entries_.begin(), entries_.end(),
        [now](const Entry& entry) { return now - entry.connected_at < kPeerRequestDeadline; });
    for (auto it = entries_.begin(); it != first_alive; ++it) {
        expired.push_back(it->peer);
    }
    entries_.erase(entries_.begin(), first_alive);
    return expired;
}

}  // namespace vocroz::session
