// SPDX-License-Identifier: AGPL-3.0-only
//
// PortMappingWorker の実装。

#include "port_mapping_worker.h"

#include <utility>

namespace vocroz::engine {

PortMappingWorker::PortMappingWorker(network::PortMapper& mapper, ResultHandler on_mapped)
    : mapper_(mapper), on_mapped_(std::move(on_mapped)) {}

PortMappingWorker::~PortMappingWorker() {
    stop();
}

void PortMappingWorker::start() {
    if (thread_.joinable()) {
        return;
    }
    {
        const std::lock_guard lock{mutex_};
        stop_requested_ = false;
    }
    thread_ = std::thread([this] { run(); });
}

void PortMappingWorker::request_map(std::uint16_t internal_port, std::chrono::seconds lifetime,
                                    std::uint64_t generation) {
    push(Job{.unmap = false,
             .internal_port = internal_port,
             .lifetime = lifetime,
             .generation = generation});
}

void PortMappingWorker::request_unmap() {
    push(Job{.unmap = true});
}

void PortMappingWorker::stop() {
    if (!thread_.joinable()) {
        return;
    }
    {
        const std::lock_guard lock{mutex_};
        stop_requested_ = true;
    }
    wake_.notify_one();
    thread_.join();
}

void PortMappingWorker::push(Job job) {
    {
        const std::lock_guard lock{mutex_};
        jobs_.push_back(job);
    }
    wake_.notify_one();
}

void PortMappingWorker::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock lock{mutex_};
            wake_.wait(lock, [this] { return stop_requested_ || !jobs_.empty(); });
            if (stop_requested_) {
                // 終了の間際に新しく開けても、使う前に閉じることになるので、割り当ては捨てる。
                std::erase_if(jobs_, [](const Job& j) { return !j.unmap; });
            }
            if (jobs_.empty()) {
                return;
            }
            job = jobs_.front();
            jobs_.pop_front();
        }
        if (job.unmap) {
            mapper_.unmap();
            continue;
        }
        auto result = mapper_.map(job.internal_port, job.lifetime);
        on_mapped_(job.generation, std::move(result));
    }
}

}  // namespace vocroz::engine
