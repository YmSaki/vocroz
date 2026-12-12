// SPDX-License-Identifier: AGPL-3.0-only
//
// 取り込める対象（ウィンドウ、画面）の一覧のポート。video-io の WgcCaptureTargetCatalog が実装する
// （docs/adr/0046-video-architecture.md）。
#pragma once

#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/video/geometry.h"
#include "vocroz/video/video_io_error.h"
#include "vocroz/video/video_source.h"

namespace vocroz::video {

/// 取り込める対象 1 つ。
struct CaptureTarget {
    /// 対象の識別子。kind と、種類に合った識別子の欄（ウィンドウは実行ファイル名とタイトル、画面は
    /// デバイス名）だけを使う。id と name は空。
    VideoSource identity;
    /// 今の大きさ（画素）。
    Size size;

    friend bool operator==(const CaptureTarget&, const CaptureTarget&) = default;
};

/// 取り込める対象の一覧。
class CaptureTargetCatalog {
public:
    virtual ~CaptureTargetCatalog() = default;

    /// 今取り込める対象を列挙する。ウィンドウは表示中で、クロークされておらず、タイトルがあり、
    /// VOCROZ 自身の窓でないもの。
    /// @return 対象の一覧。キャプチャを使えない OS なら kUnsupported
    /// スレッド安全性: pa-video のコントロールスレッドから呼ぶ。
    [[nodiscard]] virtual common::Result<std::vector<CaptureTarget>, VideoIoError>
    list_targets() = 0;
};

}  // namespace vocroz::video
