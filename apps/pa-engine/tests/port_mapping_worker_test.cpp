// SPDX-License-Identifier: AGPL-3.0-only
//
// PortMappingWorker の単体テスト。実際に作業用のスレッドを立て、フェイクの PortMapper で、
// 割り当ての結果が番号とともに届くこと、依頼の順序、止めるときに解除だけを済ませることを確かめる。

#include "port_mapping_worker.h"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "fakes/fake_port_mapper.h"

namespace vocroz::engine {
namespace {

namespace net = network;
using namespace std::chrono_literals;

// 作業用のスレッドを待つ上限。テストが固まらないためだけのもので、普段はすぐ済む。
constexpr auto kWaitLimit = std::chrono::seconds{10};

class PortMappingWorkerTest : public ::testing::Test {
protected:
    PortMappingWorkerTest() {
        mapper_.succeed = true;
        mapper_.mapping.external = net::UdpAddress::from_ipv4({203, 0, 113, 9}, 50000);
        mapper_.mapping.lifetime = 3600s;
    }

    bool wait_for_results(std::size_t count) {
        std::unique_lock lock{mutex_};
        return cv_.wait_for(lock, kWaitLimit, [&] { return results_.size() >= count; });
    }

    PortMappingWorker::ResultHandler handler() {
        return [this](std::uint64_t generation, PortMappingResult result) {
            {
                const std::lock_guard lock{mutex_};
                results_.emplace_back(generation, std::move(result));
            }
            cv_.notify_all();
        };
    }

    net::FakePortMapper mapper_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<std::pair<std::uint64_t, PortMappingResult>> results_;
};

TEST_F(PortMappingWorkerTest, DeliversMappingResultWithGeneration) {
    PortMappingWorker worker{mapper_, handler()};
    worker.start();
    worker.request_map(40000, 3600s, 7);
    ASSERT_TRUE(wait_for_results(1));
    worker.stop();
    EXPECT_EQ(results_[0].first, 7U);
    ASSERT_TRUE(results_[0].second);
    EXPECT_EQ(results_[0].second.value().external, mapper_.mapping.external);
    EXPECT_EQ(mapper_.last_internal_port, 40000);
    EXPECT_EQ(mapper_.last_lifetime, 3600s);
}

TEST_F(PortMappingWorkerTest, DeliversFailure) {
    mapper_.succeed = false;
    mapper_.error = net::NetworkError::kTimedOut;
    PortMappingWorker worker{mapper_, handler()};
    worker.start();
    worker.request_map(40000, 3600s, 1);
    ASSERT_TRUE(wait_for_results(1));
    worker.stop();
    ASSERT_FALSE(results_[0].second);
    EXPECT_EQ(results_[0].second.error(), net::NetworkError::kTimedOut);
}

TEST_F(PortMappingWorkerTest, RunsRequestsQueuedBeforeStartInOrder) {
    PortMappingWorker worker{mapper_, handler()};
    worker.request_map(40000, 3600s, 1);
    worker.request_unmap();
    worker.start();
    ASSERT_TRUE(wait_for_results(1));
    worker.stop();
    EXPECT_EQ(mapper_.map_calls, 1);
    EXPECT_EQ(mapper_.unmap_calls, 1);
}

TEST_F(PortMappingWorkerTest, StopAlwaysRunsPendingUnmap) {
    // 割り当ての途中でエンジンを止めても、開けたかもしれないポートを閉じてから終わる。
    // 割り当ては止める要求の時点で始まっていなければ捨てるので、回数は 0 か 1 になる。
    PortMappingWorker worker{mapper_, handler()};
    worker.request_map(40000, 3600s, 1);
    worker.request_unmap();
    worker.start();
    worker.stop();
    EXPECT_EQ(mapper_.unmap_calls, 1);
    EXPECT_LE(mapper_.map_calls, 1);
}

TEST_F(PortMappingWorkerTest, StopWithoutStartDoesNothing) {
    PortMappingWorker worker{mapper_, handler()};
    worker.stop();
    EXPECT_EQ(mapper_.map_calls, 0);
}

}  // namespace
}  // namespace vocroz::engine
