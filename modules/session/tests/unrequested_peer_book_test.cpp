// SPDX-License-Identifier: AGPL-3.0-only
//
// 未申請の接続の記録（申請までの期限と数の上限）のテスト。

#include "unrequested_peer_book.h"

#include <chrono>
#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include "fakes/fake_clock.h"
#include "session_constants.h"

namespace vocroz::session {
namespace {

using namespace std::chrono_literals;

TEST(UnrequestedPeerBookTest, ExpiresConnectionsWithoutRequestAtDeadline) {
    common::FakeClock clock;
    UnrequestedPeerBook book;
    EXPECT_FALSE(book.on_connected(1, clock.now()));
    clock.advance(1s);
    EXPECT_FALSE(book.on_connected(2, clock.now()));

    clock.advance(kPeerRequestDeadline - 1s - 1ms);
    EXPECT_TRUE(book.take_expired(clock.now()).empty());
    clock.advance(1ms);
    EXPECT_EQ(book.take_expired(clock.now()), std::vector<PeerHandle>{1});
    EXPECT_EQ(book.size(), 1U);
    clock.advance(1s);
    EXPECT_EQ(book.take_expired(clock.now()), std::vector<PeerHandle>{2});
    EXPECT_EQ(book.size(), 0U);
    // 一度返したものは二度返さない。
    clock.advance(1h);
    EXPECT_TRUE(book.take_expired(clock.now()).empty());
}

TEST(UnrequestedPeerBookTest, RequestedOrClosedConnectionsNeverExpire) {
    common::FakeClock clock;
    UnrequestedPeerBook book;
    EXPECT_FALSE(book.on_connected(1, clock.now()));
    EXPECT_FALSE(book.on_connected(2, clock.now()));
    EXPECT_FALSE(book.on_connected(3, clock.now()));
    book.forget(2);
    book.forget(99);  // 知らない接続は無視する
    clock.advance(kPeerRequestDeadline);
    EXPECT_EQ(book.take_expired(clock.now()), (std::vector<PeerHandle>{1, 3}));
}

TEST(UnrequestedPeerBookTest, EvictsOldestWhenLimitIsExceeded) {
    common::FakeClock clock;
    UnrequestedPeerBook book;
    for (PeerHandle peer = 1; peer <= kMaxUnrequestedPeers; ++peer) {
        EXPECT_FALSE(book.on_connected(peer, clock.now()));
        clock.advance(10ms);
    }
    EXPECT_EQ(book.size(), kMaxUnrequestedPeers);
    // 上限を超えた新しい接続は残し、いちばん古い接続を閉じさせる。
    EXPECT_EQ(book.on_connected(100, clock.now()), std::optional<PeerHandle>{1});
    EXPECT_EQ(book.on_connected(101, clock.now()), std::optional<PeerHandle>{2});
    EXPECT_EQ(book.size(), kMaxUnrequestedPeers);
    // 申請が届いて記録から外れた分だけ、追い出さずに入れる。
    book.forget(100);
    EXPECT_FALSE(book.on_connected(102, clock.now()));
}

}  // namespace
}  // namespace vocroz::session
