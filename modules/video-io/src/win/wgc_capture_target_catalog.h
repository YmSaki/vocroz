// SPDX-License-Identifier: AGPL-3.0-only
//
// video の CaptureTargetCatalog の Windows Graphics Capture による実装
// （docs/adr/0046-video-architecture.md の「キャプチャ」）。
#pragma once

#include <vector>

#include "vocroz/video/ports/capture_target_catalog.h"

namespace vocroz::video_io {

/// 取り込めるウィンドウとモニターの一覧。
/// スレッド安全性: pa-video のコントロールスレッドから呼ぶ。
class WgcCaptureTargetCatalog final : public video::CaptureTargetCatalog {
public:
    [[nodiscard]] common::Result<std::vector<video::CaptureTarget>, video::VideoIoError>
    list_targets() override;
};

}  // namespace vocroz::video_io
