// SPDX-License-Identifier: AGPL-3.0-only
//
// Windows Graphics Capture によるウィンドウと画面の取り込みのテスト。テストの中で 1
// 色のウィンドウを 出し、WARP のデバイスで取り込んで画素を確かめる。Windows Graphics Capture
// を使えない環境 （Windows 10 1903 より前、デスクトップのないセッション）ではスキップする。

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include <gtest/gtest.h>
#include <windows.h>
#include <winrt/base.h>

#include "vocroz/video_io/factories.h"

#include "support/test_window.h"
#include "support/texture_reader.h"
#include "support/waiting_source_listener.h"
#include "win/d3d11_frame_handle.h"
#include "win/d3d11_gpu_device.h"
#include "win/wgc_capture_support.h"
#include "win/win32_capture_targets.h"

namespace vocroz::video_io {
namespace {

using namespace std::chrono_literals;
using video::VideoIoError;
using video::VideoSource;
using video::VideoSourceKind;

/// 最初のフレームを待つ上限。WARP と CI の仮想の画面でも、取り込みの開始は数百 ms で済む。
constexpr auto kFrameTimeout = 10s;

std::string own_executable() {
    wchar_t path[MAX_PATH]{};
    ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    return winrt::to_string(std::filesystem::path(path).filename().wstring());
}

// 最新のフレームを、届くまで（最大 kFrameTimeout）待って返す。
std::optional<video::FrameRef> wait_for_frame(video::FrameSource& source) {
    const auto deadline = std::chrono::steady_clock::now() + kFrameTimeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto frame = source.latest_frame()) {
            return frame;
        }
        std::this_thread::sleep_for(20ms);
    }
    return std::nullopt;
}

class WgcFrameSourceTest : public ::testing::Test {
protected:
    void SetUp() override {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        if (!is_capture_supported()) {
            GTEST_SKIP() << "Windows Graphics Capture を使えない環境";
        }
        auto device = make_d3d11_gpu_device(GpuDriver::kWarp);
        ASSERT_TRUE(device);
        device_ = device.value();
    }

    std::shared_ptr<GpuDevice> device_;
    test::WaitingSourceListener listener_;
};

TEST_F(WgcFrameSourceTest, CapturesAWindowAndReportsItsLoss) {
    const std::wstring title =
        L"vocroz-video-io-capture-" + std::to_wstring(::GetCurrentProcessId());
    test::TestWindow window(title, RGB(255, 0, 0));
    ASSERT_NE(window.handle(), nullptr);

    VideoSource source;
    source.id = "src-window";
    source.kind = VideoSourceKind::kWindow;
    source.window_executable = own_executable();
    source.window_title = winrt::to_string(title);
    auto capture = make_wgc_frame_source(device_, source, listener_);
    ASSERT_TRUE(capture) << static_cast<int>(capture.error());

    const auto frame = wait_for_frame(*capture.value());
    ASSERT_TRUE(frame) << "フレームが届かない";
    EXPECT_GT(frame->size.width, 0u);
    EXPECT_GT(frame->size.height, 0u);
    EXPECT_NE(frame->captured_qpc, 0);
    // 窓の中央はクライアント領域なので、塗った赤が映っている。
    const auto& handle = dynamic_cast<const D3d11FrameHandle&>(*frame->handle);
    const auto pixels = test::read_pixels(*device_, handle.texture());
    ASSERT_TRUE(pixels);
    const auto center = pixels->at(frame->size.width / 2, frame->size.height / 2);
    EXPECT_NEAR(center[0], 0, 8);
    EXPECT_NEAR(center[1], 0, 8);
    EXPECT_NEAR(center[2], 255, 8);

    // 窓を閉じると、喪失を 1 回だけ知らせ、以後はフレームを返さない。
    window.close();
    const auto lost = listener_.wait_for(1, kFrameTimeout);
    ASSERT_EQ(lost.size(), 1u);
    EXPECT_EQ(lost.front(), "src-window");
    EXPECT_FALSE(capture.value()->latest_frame());
    std::this_thread::sleep_for(100ms);
    EXPECT_EQ(listener_.wait_for(2, 0ms).size(), 1u);
}

TEST_F(WgcFrameSourceTest, CapturesADisplay) {
    const auto displays = enumerate_displays();
    if (displays.empty()) {
        GTEST_SKIP() << "モニターがない環境";
    }
    VideoSource source;
    source.id = "src-display";
    source.kind = VideoSourceKind::kDisplay;
    source.display_device = displays.front().device;
    source.capture_cursor = true;
    auto capture = make_wgc_frame_source(device_, source, listener_);
    ASSERT_TRUE(capture) << static_cast<int>(capture.error());

    const auto frame = wait_for_frame(*capture.value());
    ASSERT_TRUE(frame) << "フレームが届かない";
    EXPECT_GT(frame->size.width, 0u);
    EXPECT_GT(frame->size.height, 0u);
}

TEST_F(WgcFrameSourceTest, DoesNotFallBackWhenTheTargetIsMissing) {
    // 見つからない対象は、ほかの窓やモニターへ切り替えずに失敗する。
    VideoSource window;
    window.id = "src-missing";
    window.kind = VideoSourceKind::kWindow;
    window.window_executable = own_executable();
    window.window_title = "vocroz-video-io-no-such-window";
    auto missing_window = make_wgc_frame_source(device_, window, listener_);
    ASSERT_FALSE(missing_window);
    EXPECT_EQ(missing_window.error(), VideoIoError::kSourceUnavailable);

    VideoSource display;
    display.id = "src-missing-display";
    display.kind = VideoSourceKind::kDisplay;
    display.display_device = "\\\\.\\DISPLAY999";
    auto missing_display = make_wgc_frame_source(device_, display, listener_);
    ASSERT_FALSE(missing_display);
    EXPECT_EQ(missing_display.error(), VideoIoError::kSourceUnavailable);

    VideoSource still;
    still.id = "src-still";
    still.kind = VideoSourceKind::kStillImage;
    still.still_image_path = "a.png";
    auto wrong_kind = make_wgc_frame_source(device_, still, listener_);
    ASSERT_FALSE(wrong_kind);
    EXPECT_EQ(wrong_kind.error(), VideoIoError::kSourceUnavailable);
}

TEST_F(WgcFrameSourceTest, MatchesTheExecutableNameIgnoringCase) {
    const std::wstring title = L"vocroz-video-io-case-" + std::to_wstring(::GetCurrentProcessId());
    test::TestWindow window(title, RGB(0, 0, 255));
    ASSERT_NE(window.handle(), nullptr);
    std::string upper = own_executable();
    for (char& c : upper) {
        c = static_cast<char>(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    }
    EXPECT_EQ(find_window(upper, winrt::to_string(title)), window.handle());
    EXPECT_FALSE(find_window(upper, winrt::to_string(title) + "x"));
}

}  // namespace
}  // namespace vocroz::video_io
