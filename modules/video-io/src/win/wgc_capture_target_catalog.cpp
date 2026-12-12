// SPDX-License-Identifier: AGPL-3.0-only
//
// wgc_capture_target_catalog.h の実装。

#include "win/wgc_capture_target_catalog.h"

#include "win/wgc_capture_support.h"
#include "win/win32_capture_targets.h"

namespace vocroz::video_io {

common::Result<std::vector<video::CaptureTarget>, video::VideoIoError>
WgcCaptureTargetCatalog::list_targets() {
    // 取り込めない OS で一覧だけを見せると、選んでも映らない。UI に理由（UNSUPPORTED）を示すため
    // 一覧ごと失敗にする。
    if (!is_capture_supported()) {
        return common::make_unexpected(video::VideoIoError::kUnsupported);
    }
    std::vector<video::CaptureTarget> targets;
    for (const auto& display : enumerate_displays()) {
        video::VideoSource identity;
        identity.kind = video::VideoSourceKind::kDisplay;
        identity.display_device = display.device;
        targets.push_back(video::CaptureTarget{std::move(identity), display.size});
    }
    for (const auto& window : enumerate_windows()) {
        if (is_own_window(window)) {
            continue;
        }
        video::VideoSource identity;
        identity.kind = video::VideoSourceKind::kWindow;
        identity.window_executable = window.executable;
        identity.window_title = window.title;
        targets.push_back(video::CaptureTarget{std::move(identity), window.size});
    }
    return targets;
}

}  // namespace vocroz::video_io
