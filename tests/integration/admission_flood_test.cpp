// SPDX-License-Identifier: AGPL-3.0-only
//
// 申請を送らない接続の大量の結合テスト（Issue #187）。
// 親機の静的公開鍵を知る者が、鍵交換だけを済ませてキープアライブを続ける接続を、親機の接続の上限
// （64）を超えて張っても、正規の子機が招待で参加して承認され、音を届けられることを確かめる。
// 親機は申請のない接続の数を上限（16）までに抑え、超えたら古いものから閉じ、申請までの期限（10 秒）
// が過ぎたものも閉じる（docs/adr/0055-unrequested-peer-limits.md）。

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <gtest/gtest.h>

#include "vocroz/control_protocol/commands.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/test_harness/ensemble_simulation.h"

namespace vocroz::test_harness {
namespace {

namespace cp = control_protocol;
using namespace std::chrono_literals;

// 親機の接続の上限（pa-engine の kMaxPeerConnections）を十分に超える数。
constexpr std::size_t kAttackers = 100;
// 親機が保つ申請のない接続の上限（session の kMaxUnrequestedPeers）。
constexpr std::size_t kMaxUnrequestedPeers = 16;

netsim::NodeAddress attacker_address(std::size_t i) {
    // 子機のアドレス（host = 2 から）と重ならないよう、離れた番号にする。
    return netsim::NodeAddress{.host = 1000 + static_cast<std::uint32_t>(i), .port = 50000};
}

class AdmissionFloodTest : public ::testing::Test {
protected:
    AdmissionFloodTest() {
        EnsembleConfig config;
        config.client_names = {"Vo"};
        config.link = netsim::parse_fault_profile("delay=10ms,jitter=2ms,seed=11").value();
        simulation_ = std::make_unique<EnsembleSimulation>(std::move(config));
    }

    cp::MixerSnapshot host_snapshot() {
        return simulation_->host().session().snapshot();
    }

    void start_session() {
        ASSERT_TRUE(
            simulation_->host_command(host_snapshot().session.entity_id, cp::CreateSession{}));
        ASSERT_TRUE(simulation_->invite());
    }

    // 申請を送らない接続を count 個、少しずつ間を空けて張る。
    void flood(std::size_t first, std::size_t count) {
        for (std::size_t i = first; i < first + count; ++i) {
            attackers_.push_back(&simulation_->add_idle_peer(attacker_address(i)));
            simulation_->run_for(5ms);
        }
    }

    std::unique_ptr<EnsembleSimulation> simulation_;
    std::vector<IdlePeer*> attackers_;
};

// 接続の上限を超える数の、申請しない接続を張られても、正規の子機は参加でき、承認待ちの子機は
// 後から来る申請しない接続に追い出されない。申請しない接続は期限で閉じられ、正規の子機だけが残る。
TEST_F(AdmissionFloodTest, LegitimateClientJoinsWhileIdleConnectionsFloodTheHost) {
    start_session();
    flood(0, kAttackers);
    simulation_->run_for(500ms);
    std::size_t established = 0;
    for (const IdlePeer* attacker : attackers_) {
        established += attacker->established() ? 1 : 0;
    }
    // 親機はすべての鍵交換に応えたが、申請のない接続は上限までしか保たない。
    EXPECT_EQ(established, kAttackers);
    EXPECT_LE(simulation_->host().peer_count(), kMaxUnrequestedPeers);

    ASSERT_TRUE(simulation_->client_command(0, cp::Join{*simulation_->invite()}));
    simulation_->run_for(300ms);
    ASSERT_EQ(simulation_->client(0).session().snapshot().client_state,
              cp::ClientState::kWaitingApproval);
    ASSERT_EQ(host_snapshot().pending.size(), 1U);

    // 承認を待つ間にも申請しない接続が押し寄せる。承認待ちの子機は数に入らないので追い出されない。
    flood(kAttackers, kAttackers);
    ASSERT_EQ(host_snapshot().pending.size(), 1U);
    ASSERT_TRUE(simulation_->host_command(host_snapshot().pending.front().entity_id,
                                          cp::ApproveParticipant{}));
    simulation_->run_for(300ms);
    EXPECT_EQ(simulation_->client(0).session().snapshot().client_state,
              cp::ClientState::kConnected);
    ASSERT_EQ(host_snapshot().channels.size(), 1U);
    EXPECT_EQ(host_snapshot().channels.front().connection_state, cp::ConnectionState::kConnected);

    // キープアライブを続けていても、申請までの期限が過ぎたら閉じられる。正規の子機は残る。
    simulation_->run_for(11s);
    EXPECT_EQ(simulation_->host().peer_count(), 1U);
    EXPECT_EQ(simulation_->client(0).session().snapshot().client_state,
              cp::ClientState::kConnected);
    EXPECT_EQ(host_snapshot().channels.front().connection_state, cp::ConnectionState::kConnected);
}

}  // namespace
}  // namespace vocroz::test_harness
