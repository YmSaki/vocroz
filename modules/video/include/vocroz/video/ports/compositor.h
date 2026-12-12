// SPDX-License-Identifier: AGPL-3.0-only
//
// レイヤーの一覧から 1 枚のフレームを合成するポート。video-io の D3d11Compositor が実装する
// （docs/adr/0046-video-architecture.md）。描き方（位置、切り取り、不透明度）は plan_composition()
// で決めたものをそのまま描く。
#pragma once

#include <span>

#include "vocroz/common/result.h"
#include "vocroz/video/frame_ref.h"
#include "vocroz/video/geometry.h"
#include "vocroz/video/video_canvas.h"
#include "vocroz/video/video_io_error.h"

namespace vocroz::video {

/// 描くレイヤー 1 つ。
struct ComposeItem {
    FrameRef frame;
    /// フレームから読む範囲（画素）。
    Rect source_rect;
    /// キャンバスに描く範囲（画素）。
    Rect dest_rect;
    double opacity = 1.0;
};

/// フレームの合成。
class Compositor {
public:
    virtual ~Compositor() = default;

    /// 黒い背景に items を奥から手前の順に描く。items が空なら黒い画面になる。
    /// @return 合成したフレーム。GPU のデバイスが失われたら kDeviceLost
    /// スレッド安全性: pa-video の合成スレッドからだけ呼ぶ。
    [[nodiscard]] virtual common::Result<FrameRef, VideoIoError> compose(
        const VideoCanvas& canvas, std::span<const ComposeItem> items) = 0;
};

}  // namespace vocroz::video
