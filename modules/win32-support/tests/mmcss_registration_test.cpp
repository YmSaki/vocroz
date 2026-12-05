// SPDX-License-Identifier: AGPL-3.0-only
//
// mmcss_registration.h のテスト。
// CI のランナーでは MMCSS のサービスが動いていないことがあるので、登録の成否は問わず、
// 破棄で登録を戻せることだけを確かめる。

#include "vocroz/win32_support/mmcss_registration.h"

#include <thread>

#include <gtest/gtest.h>

namespace vocroz::win32_support {
namespace {

TEST(MmcssRegistrationTest, RegistersAndRevertsOnTheSameThread) {
    std::thread thread([] {
        bool first = false;
        {
            const MmcssRegistration mmcss;
            first = mmcss.is_registered();
        }
        // 破棄で戻したので、同じスレッドでもう一度登録すると、1 回目と同じ結果になる。
        const MmcssRegistration again;
        EXPECT_EQ(again.is_registered(), first);
    });
    thread.join();
}

}  // namespace
}  // namespace vocroz::win32_support
