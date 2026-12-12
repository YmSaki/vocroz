// SPDX-License-Identifier: AGPL-3.0-only
//
// qpc_performance_counter.h の実装。

#include "win/qpc_performance_counter.h"

#include <windows.h>

namespace vocroz::engine::win {

QpcPerformanceCounter::QpcPerformanceCounter() noexcept : frequency_(0) {
    LARGE_INTEGER frequency{};
    ::QueryPerformanceFrequency(&frequency);
    frequency_ = frequency.QuadPart;
}

std::int64_t QpcPerformanceCounter::now() const noexcept VOCROZ_NONBLOCKING {
    LARGE_INTEGER counter{};
    ::QueryPerformanceCounter(&counter);
    return counter.QuadPart;
}

std::int64_t QpcPerformanceCounter::frequency() const noexcept {
    return frequency_;
}

}  // namespace vocroz::engine::win
