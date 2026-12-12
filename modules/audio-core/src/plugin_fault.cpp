// SPDX-License-Identifier: AGPL-3.0-only
//
// PluginFault の実装。印は一方向にしか変わらず、最初の理由だけを残すので、1 つの atomic の
// compare_exchange で足りる。

#include "vocroz/audio_core/plugin_fault.h"

namespace vocroz::audio_core {

void PluginFault::raise(PluginProcessStatus reason) noexcept VOCROZ_NONBLOCKING {
    const PluginProcessStatus cause =
        reason == PluginProcessStatus::kOk ? PluginProcessStatus::kFailed : reason;
    PluginProcessStatus expected = PluginProcessStatus::kOk;
    // 読む側は印を見て通知するだけで、ほかのデータを受け渡さないので relaxed で足りる。
    reason_.compare_exchange_strong(expected, cause, std::memory_order_relaxed,
                                    std::memory_order_relaxed);
}

bool PluginFault::raised() const noexcept VOCROZ_NONBLOCKING {
    return reason_.load(std::memory_order_relaxed) != PluginProcessStatus::kOk;
}

PluginProcessStatus PluginFault::reason() const noexcept VOCROZ_NONBLOCKING {
    return reason_.load(std::memory_order_relaxed);
}

}  // namespace vocroz::audio_core
