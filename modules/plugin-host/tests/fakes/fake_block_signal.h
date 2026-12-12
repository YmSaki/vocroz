// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の BlockSignal。合図の回数を数えるだけで、待たない。ホストの処理はテストが
// IsolatedBlockServer::serve_pending() を呼んで進めるので、実時間に依らず決定的に動く。
#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>

#include "vocroz/plugin_host/ports/block_signal.h"

namespace vocroz::plugin_host {

/// 回数を数える合図。
class FakeBlockSignal final : public BlockSignal {
public:
    void notify() noexcept VOCROZ_NONBLOCKING override {
        notified_.fetch_add(1, std::memory_order_relaxed);
    }

    /// 溜まった合図があれば 1 つ使って true を返す。待たない。
    [[nodiscard]] bool wait_for(std::chrono::milliseconds /*timeout*/) noexcept override {
        if (notified_.load(std::memory_order_relaxed) > consumed_) {
            ++consumed_;
            return true;
        }
        return false;
    }

    /// notify() が呼ばれた回数を返す。
    [[nodiscard]] std::size_t notified() const noexcept {
        return notified_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<std::size_t> notified_{0};
    std::size_t consumed_ = 0;
};

}  // namespace vocroz::plugin_host
