// SPDX-License-Identifier: AGPL-3.0-only
//
// HostPortMapping の単体テスト。依頼を記録するだけの PortMappingRequests で、結果をテストが決めた
// 順に返し、外部アドレスの通知、寿命の半分での更新、失敗時にホールパンチだけで続けること、
// セッションの終了での解除を確かめる。

#include "host_port_mapping.h"

#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include "fakes/fake_clock.h"
#include "fakes/fake_logger.h"

namespace vocroz::engine {
namespace {

namespace net = network;
using namespace std::chrono_literals;

const net::UdpAddress kExternal = net::UdpAddress::from_ipv4({203, 0, 113, 9}, 50000);
const net::UdpAddress kOtherExternal = net::UdpAddress::from_ipv4({203, 0, 113, 10}, 50001);

// 依頼を記録するだけの PortMappingRequests。
class RecordingRequests final : public PortMappingRequests {
public:
    struct MapRequest {
        std::uint16_t internal_port;
        std::chrono::seconds lifetime;
        std::uint64_t generation;
    };

    void request_map(std::uint16_t internal_port, std::chrono::seconds lifetime,
                     std::uint64_t generation) override {
        maps.push_back({internal_port, lifetime, generation});
        order.push_back('m');
    }

    void request_unmap() override {
        ++unmaps;
        order.push_back('u');
    }

    std::vector<MapRequest> maps;
    int unmaps = 0;
    std::vector<char> order;
};

PortMappingResult mapped(const net::UdpAddress& external, std::chrono::seconds lifetime) {
    return net::PortMapping{
        .external = external, .lifetime = lifetime, .method = net::PortMappingMethod::kNatPmp};
}

PortMappingResult failed() {
    return common::make_unexpected(net::NetworkError::kNoGateway);
}

class HostPortMappingTest : public ::testing::Test {
protected:
    HostPortMappingTest()
        : mapping_(HostPortMapping::Ports{requests_, clock_, logger_}, 40000,
                   [this](const std::optional<net::UdpAddress>& a) { addresses_.push_back(a); }) {}

    // 最後に依頼した割り当ての結果を返す。
    void answer(const PortMappingResult& result) {
        mapping_.on_mapped(requests_.maps.back().generation, result);
    }

    common::FakeClock clock_;
    common::FakeLogger logger_;
    RecordingRequests requests_;
    std::vector<std::optional<net::UdpAddress>> addresses_;
    HostPortMapping mapping_;
};

TEST_F(HostPortMappingTest, StartRequestsMappingOfPeerPortWithOneHourLifetime) {
    mapping_.start();
    ASSERT_EQ(requests_.maps.size(), 1U);
    EXPECT_EQ(requests_.maps[0].internal_port, 40000);
    EXPECT_EQ(requests_.maps[0].lifetime, 3600s);
    EXPECT_TRUE(mapping_.active());
    // 結果を待つ間は何も知らせない（ホールパンチの候補だけで登録を続ける）。
    EXPECT_TRUE(addresses_.empty());
}

TEST_F(HostPortMappingTest, StartWhileActiveDoesNotRequestAgain) {
    mapping_.start();
    mapping_.start();
    EXPECT_EQ(requests_.maps.size(), 1U);
}

TEST_F(HostPortMappingTest, SuccessReportsExternalAddress) {
    mapping_.start();
    answer(mapped(kExternal, 3600s));
    ASSERT_EQ(addresses_.size(), 1U);
    EXPECT_EQ(addresses_[0], kExternal);
    EXPECT_EQ(mapping_.external_address(), kExternal);
}

TEST_F(HostPortMappingTest, FailureContinuesWithoutCandidateAndDoesNotRetry) {
    mapping_.start();
    answer(failed());
    EXPECT_TRUE(addresses_.empty());
    EXPECT_FALSE(mapping_.external_address());
    EXPECT_TRUE(mapping_.active());
    clock_.advance(2h);
    mapping_.poll();
    EXPECT_EQ(requests_.maps.size(), 1U);
}

TEST_F(HostPortMappingTest, RefreshesAtHalfOfGrantedLifetime) {
    mapping_.start();
    answer(mapped(kExternal, 600s));
    clock_.advance(299s);
    mapping_.poll();
    EXPECT_EQ(requests_.maps.size(), 1U);
    clock_.advance(1s);
    mapping_.poll();
    EXPECT_EQ(requests_.maps.size(), 2U);
    // 結果を待つ間は重ねて依頼しない。
    clock_.advance(600s);
    mapping_.poll();
    EXPECT_EQ(requests_.maps.size(), 2U);
}

TEST_F(HostPortMappingTest, UnlimitedLifetimeIsNotRefreshed) {
    mapping_.start();
    answer(mapped(kExternal, 0s));
    clock_.advance(24h);
    mapping_.poll();
    EXPECT_EQ(requests_.maps.size(), 1U);
}

TEST_F(HostPortMappingTest, VeryShortLifetimeIsRefreshedNoFasterThanFloor) {
    mapping_.start();
    answer(mapped(kExternal, 2s));
    clock_.advance(5s);
    mapping_.poll();
    EXPECT_EQ(requests_.maps.size(), 1U);
    clock_.advance(5s);
    mapping_.poll();
    EXPECT_EQ(requests_.maps.size(), 2U);
}

TEST_F(HostPortMappingTest, RefreshWithNewAddressReportsIt) {
    mapping_.start();
    answer(mapped(kExternal, 600s));
    clock_.advance(300s);
    mapping_.poll();
    answer(mapped(kOtherExternal, 600s));
    ASSERT_EQ(addresses_.size(), 2U);
    EXPECT_EQ(addresses_[1], kOtherExternal);
}

TEST_F(HostPortMappingTest, RefreshWithSameAddressDoesNotReport) {
    mapping_.start();
    answer(mapped(kExternal, 600s));
    clock_.advance(300s);
    mapping_.poll();
    answer(mapped(kExternal, 600s));
    EXPECT_EQ(addresses_.size(), 1U);
}

TEST_F(HostPortMappingTest, RefreshFailureDropsCandidateAndRetriesLater) {
    mapping_.start();
    answer(mapped(kExternal, 600s));
    clock_.advance(300s);
    mapping_.poll();
    answer(failed());
    ASSERT_EQ(addresses_.size(), 2U);
    EXPECT_EQ(addresses_[1], std::nullopt);
    // 次の更新の時刻（希望する寿命の半分）に試し直し、開けられたら候補に戻す。
    clock_.advance(1799s);
    mapping_.poll();
    EXPECT_EQ(requests_.maps.size(), 2U);
    clock_.advance(1s);
    mapping_.poll();
    ASSERT_EQ(requests_.maps.size(), 3U);
    answer(mapped(kExternal, 600s));
    ASSERT_EQ(addresses_.size(), 3U);
    EXPECT_EQ(addresses_[2], kExternal);
}

TEST_F(HostPortMappingTest, StopUnmapsAndWithdrawsAddress) {
    mapping_.start();
    answer(mapped(kExternal, 3600s));
    mapping_.stop();
    EXPECT_EQ(requests_.unmaps, 1);
    ASSERT_EQ(addresses_.size(), 2U);
    EXPECT_EQ(addresses_[1], std::nullopt);
    EXPECT_FALSE(mapping_.active());
    clock_.advance(2h);
    mapping_.poll();
    EXPECT_EQ(requests_.maps.size(), 1U);
}

TEST_F(HostPortMappingTest, StopWhileMappingQueuesUnmapAfterMapAndIgnoresLateResult) {
    mapping_.start();
    const auto generation = requests_.maps.back().generation;
    mapping_.stop();
    EXPECT_EQ(requests_.order, (std::vector<char>{'m', 'u'}));
    // セッションが終わった後に届いた結果は使わない（解除はすでに積んである）。
    mapping_.on_mapped(generation, mapped(kExternal, 3600s));
    EXPECT_TRUE(addresses_.empty());
    EXPECT_FALSE(mapping_.external_address());
}

TEST_F(HostPortMappingTest, StopWithoutStartDoesNothing) {
    mapping_.stop();
    EXPECT_EQ(requests_.unmaps, 0);
    EXPECT_TRUE(addresses_.empty());
}

TEST_F(HostPortMappingTest, ResultOfPreviousSessionIsIgnored) {
    mapping_.start();
    const auto old_generation = requests_.maps.back().generation;
    mapping_.stop();
    mapping_.start();
    mapping_.on_mapped(old_generation, mapped(kOtherExternal, 3600s));
    EXPECT_TRUE(addresses_.empty());
    answer(mapped(kExternal, 3600s));
    ASSERT_EQ(addresses_.size(), 1U);
    EXPECT_EQ(addresses_[0], kExternal);
}

}  // namespace
}  // namespace vocroz::engine
