// SPDX-License-Identifier: AGPL-3.0-only
//
// com_utils.h（ComApartment、CoTaskMemPtr、UniqueHandle）のテスト。
// 別スレッドで動かし、テストのプロセスのメインスレッドの COM の状態に左右されないようにする。

#include "vocroz/win32_support/com_utils.h"

#include <thread>

#include <gtest/gtest.h>

namespace vocroz::win32_support {
namespace {

// 新しいスレッドで fn を実行し、終わるまで待つ。
template <typename Fn>
void run_on_new_thread(Fn fn) {
    std::thread thread(fn);
    thread.join();
}

// このスレッドが COM を明示的に初期化しているかどうかを返す。
// ほかのスレッドが MTA を持つと、初期化していないスレッドも暗黙の MTA として報告されるので除く。
bool com_is_initialized() {
    APTTYPE type{};
    APTTYPEQUALIFIER qualifier{};
    return SUCCEEDED(::CoGetApartmentType(&type, &qualifier)) &&
           qualifier != APTTYPEQUALIFIER_IMPLICIT_MTA;
}

TEST(ComApartmentTest, InitializesMtaAndUninitializesOnDestruction) {
    run_on_new_thread([] {
        {
            const ComApartment com;
            EXPECT_TRUE(com.is_ready());
            APTTYPE type{};
            APTTYPEQUALIFIER qualifier{};
            ASSERT_TRUE(SUCCEEDED(::CoGetApartmentType(&type, &qualifier)));
            EXPECT_EQ(type, APTTYPE_MTA);
        }
        // 破棄で解除したので、このスレッドの COM は初期化されていない。
        EXPECT_FALSE(com_is_initialized());
    });
}

TEST(ComApartmentTest, KeepsExistingStaWithoutUninitializing) {
    run_on_new_thread([] {
        ASSERT_TRUE(SUCCEEDED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
        {
            const ComApartment com;
            EXPECT_TRUE(com.is_ready());
        }
        // STA は呼び出し側のものなので、ComApartment の破棄では解除されない。
        APTTYPE type{};
        APTTYPEQUALIFIER qualifier{};
        ASSERT_TRUE(SUCCEEDED(::CoGetApartmentType(&type, &qualifier)));
        // プロセスで最初に STA を初期化したスレッドは、メインの STA として報告される。
        EXPECT_TRUE(type == APTTYPE_STA || type == APTTYPE_MAINSTA);
        ::CoUninitialize();
    });
}

TEST(CoTaskMemPtrTest, FreesMemoryAllocatedByCoTaskMemAlloc) {
    // 解放の結果は観測できないので、確保したメモリを所有して破棄できること（クラッシュしないこと）を確かめる。
    CoTaskMemPtr<int> memory(static_cast<int*>(::CoTaskMemAlloc(sizeof(int))));
    ASSERT_NE(memory, nullptr);
    *memory = 1;
    memory.reset();
    EXPECT_EQ(memory, nullptr);
}

TEST(UniqueHandleTest, ClosesHandleOnDestruction) {
    HANDLE raw = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ASSERT_NE(raw, nullptr);
    HANDLE duplicate = nullptr;
    ASSERT_TRUE(::DuplicateHandle(::GetCurrentProcess(), raw, ::GetCurrentProcess(), &duplicate, 0,
                                  FALSE, DUPLICATE_SAME_ACCESS));
    {
        const UniqueHandle handle(raw);
        EXPECT_EQ(handle.get(), raw);
    }
    // 元のハンドルは閉じられたので、もう一度閉じようとすると失敗する。
    DWORD flags = 0;
    EXPECT_FALSE(::GetHandleInformation(raw, &flags));
    ::CloseHandle(duplicate);
}

TEST(UniqueHandleTest, DefaultConstructedHoldsNoHandle) {
    const UniqueHandle handle;
    EXPECT_EQ(handle.get(), nullptr);
}

}  // namespace
}  // namespace vocroz::win32_support
