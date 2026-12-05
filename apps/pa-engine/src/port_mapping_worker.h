// SPDX-License-Identifier: AGPL-3.0-only
//
// 自動ポート開放の作業用のスレッド（docs/adr/0028-engine-assembly.md）。
// PCP、NAT-PMP、UPnP-IGD の順に試すと、ゲートウェイの応答を待って数秒かかることがある
// （docs/adr/0021-udp-socket-and-nat-traversal.md）。コントロールスレッドを止めないよう、
// network の PortMapper はこのスレッドだけで呼ぶ。結果は ResultHandler でこのスレッドから知らせ、
// 受け取る側がコントロールスレッドのループに積んで HostPortMapping に渡す。
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include "vocroz/network/ports/port_mapper.h"

#include "port_mapping_requests.h"

namespace vocroz::engine {

/// PortMapper を作業用のスレッドで呼ぶ PortMappingRequests。
/// スレッド安全性: start()、request_map()、request_unmap()、stop() はコントロールスレッドから呼ぶ。
/// ResultHandler は作業用のスレッドから呼ばれる。
class PortMappingWorker final : public PortMappingRequests {
public:
    /// 割り当ての結果の受け取り手。作業用のスレッドから呼ぶ。
    using ResultHandler = std::function<void(std::uint64_t generation, PortMappingResult result)>;

    /// @param mapper     ポート開放の実装。このオブジェクトより長く生存させ、このスレッドだけが使う
    /// @param on_mapped  割り当ての結果の受け取り手
    PortMappingWorker(network::PortMapper& mapper, ResultHandler on_mapped);
    /// 動いていれば stop() する。
    ~PortMappingWorker() override;
    PortMappingWorker(const PortMappingWorker&) = delete;
    PortMappingWorker& operator=(const PortMappingWorker&) = delete;

    /// スレッドを立てる。start() の前に積んだ依頼は、立てたあとに実行する。
    void start();

    void request_map(std::uint16_t internal_port, std::chrono::seconds lifetime,
                     std::uint64_t generation) override;
    void request_unmap() override;

    /// まだ始めていない割り当ての依頼を捨て、解除の依頼を済ませてからスレッドを join する。
    /// エンジンの終了時に開けたポートを閉じるため、解除は捨てない。実行中の依頼があれば、
    /// それが済むまで待つ（PortMapper の再送の上限で終わる）。動いていなければ何もしない。
    void stop();

private:
    // 依頼 1 つ。unmap が true なら解除、false なら割り当て。
    struct Job {
        bool unmap = false;
        std::uint16_t internal_port = 0;
        std::chrono::seconds lifetime{0};
        std::uint64_t generation = 0;
    };

    void run();
    void push(Job job);

    network::PortMapper& mapper_;
    ResultHandler on_mapped_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Job> jobs_;
    bool stop_requested_ = false;
    std::thread thread_;
};

}  // namespace vocroz::engine
