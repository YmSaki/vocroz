// SPDX-License-Identifier: AGPL-3.0-only
//
// bad_plugin_faults.h の実装。

#include "bad_plugin_faults.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <thread>

namespace vocroz::tools {

void crash_now() noexcept {
    // volatile
    // を付け、コンパイラーが未定義動作として書き込みを消したり別の命令に替えたりしないようにする。
    int* volatile target = nullptr;
    *target = 1;
    // ここには来ない。[[noreturn]] を守るための保険。
    std::abort();
}

void hang_forever() noexcept {
    // 誰も立てない旗を見続ける。旗を見ない無限ループは C++
    // では未定義動作で、消されることがあるため。
    static std::atomic<bool> released{false};
    while (!released.load(std::memory_order_relaxed)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::abort();
}

}  // namespace vocroz::tools
