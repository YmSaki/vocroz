// SPDX-License-Identifier: AGPL-3.0-only
//
// 取り込める対象の一覧のテスト。テストの中で出したウィンドウ（このプロセスの窓）が一覧に載らない
// ことと、載った対象が保存できる識別子を持つことを確かめる。

#include <algorithm>
#include <string>

#include <gtest/gtest.h>
#include <windows.h>
#include <winrt/base.h>

#include "vocroz/video/constants.h"
#include "vocroz/video_io/factories.h"

#include "support/test_window.h"
#include "win/wgc_capture_support.h"
#include "win/win32_capture_targets.h"

namespace vocroz::video_io {
namespace {

using video::VideoSourceKind;

class WgcCaptureTargetCatalogTest : public ::testing::Test {
protected:
    void SetUp() override {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    }
};

TEST_F(WgcCaptureTargetCatalogTest, ReportsUnsupportedWhenCaptureIsUnavailable) {
    auto catalog = make_wgc_capture_target_catalog();
    auto targets = catalog->list_targets();
    if (is_capture_supported()) {
        EXPECT_TRUE(targets);
    } else {
        ASSERT_FALSE(targets);
        EXPECT_EQ(targets.error(), video::VideoIoError::kUnsupported);
    }
}

TEST_F(WgcCaptureTargetCatalogTest, ExcludesOwnWindowsAndListsStorableIdentities) {
    if (!is_capture_supported()) {
        GTEST_SKIP() << "Windows Graphics Capture を使えない環境";
    }
    const std::wstring title =
        L"vocroz-video-io-catalog-" + std::to_wstring(::GetCurrentProcessId());
    test::TestWindow window(title, RGB(0, 255, 0));
    ASSERT_NE(window.handle(), nullptr);
    const std::string utf8_title = winrt::to_string(title);

    // Win32 の列挙には載る（表示中でタイトルがある）が、一覧からは自分の窓として除く。
    const auto windows = enumerate_windows();
    const auto own = std::ranges::find_if(
        windows, [&](const WindowTarget& target) { return target.window == window.handle(); });
    ASSERT_NE(own, windows.end());
    EXPECT_EQ(own->title, utf8_title);
    EXPECT_TRUE(is_own_window(*own));

    auto targets = make_wgc_capture_target_catalog()->list_targets();
    ASSERT_TRUE(targets);
    for (const auto& target : targets.value()) {
        EXPECT_TRUE(target.identity.id.empty());
        EXPECT_TRUE(target.identity.name.empty());
        switch (target.identity.kind) {
            case VideoSourceKind::kWindow:
                EXPECT_NE(target.identity.window_title, utf8_title);
                EXPECT_FALSE(target.identity.window_executable.empty());
                EXPECT_FALSE(target.identity.window_title.empty());
                EXPECT_LE(target.identity.window_title.size(), video::kMaxCaptureIdentifierBytes);
                EXPECT_TRUE(target.identity.display_device.empty());
                break;
            case VideoSourceKind::kDisplay:
                EXPECT_FALSE(target.identity.display_device.empty());
                EXPECT_GT(target.size.width, 0u);
                EXPECT_GT(target.size.height, 0u);
                EXPECT_TRUE(target.identity.window_title.empty());
                break;
            case VideoSourceKind::kStillImage:
                ADD_FAILURE() << "静止画は一覧に載らない";
                break;
        }
    }
}

TEST_F(WgcCaptureTargetCatalogTest, ExcludesVocrozExecutablesByName) {
    WindowTarget target;
    target.process_id = 0;
    target.title = "VOCROZ";
    for (const char* executable : {"remote-pa.exe", "PA-ENGINE.EXE", "pa-video.exe"}) {
        target.executable = executable;
        EXPECT_TRUE(is_own_window(target)) << executable;
    }
    target.executable = "obs64.exe";
    EXPECT_FALSE(is_own_window(target));
}

}  // namespace
}  // namespace vocroz::video_io
