// SPDX-License-Identifier: AGPL-3.0-only
//
// ソースの取り込みを始めるポート。pa-video のコンポジションルートが video-io のファクトリー
// （make_wgc_frame_source()、make_wic_still_image_source()）で実装する
// （docs/adr/0046-video-architecture.md）。VideoPipeline は、pa-engine から受け取ったソースの
// 対象ごとにこれを呼び、取り込みの方式（Windows Graphics Capture、WIC）を知らずに済ませる。
#pragma once

#include <memory>
#include <string>

#include "vocroz/common/result.h"
#include "vocroz/video/ports/frame_source.h"
#include "vocroz/video/ports/frame_source_listener.h"
#include "vocroz/video/video_io_error.h"
#include "vocroz/video/video_source.h"

namespace vocroz::video {

/// ソースの取り込みの開始。
class FrameSourceFactory {
public:
    virtual ~FrameSourceFactory() = default;

    /// source の対象を探して取り込みを始める。見つからなくても、ほかの対象へは切り替えない。
    /// @param source       取り込む対象（検証済み）
    /// @param media_folder メディアフォルダの絶対パス（UTF-8）。静止画はここからの相対パスで読む
    /// @param listener 対象の喪失を知らせる先。返したソースより長く生存させる
    /// @return ソース。この PC で使えない方式なら kUnsupported、対象が見つからないか読めなければ
    ///         kSourceUnavailable、GPU のデバイスが失われていれば kDeviceLost
    /// スレッド安全性: pa-video のコントロールスレッドから呼ぶ。返したソースの破棄も
    /// コントロールスレッドで行う。
    [[nodiscard]] virtual common::Result<std::unique_ptr<FrameSource>, VideoIoError> create(
        const VideoSource& source, const std::string& media_folder,
        FrameSourceListener& listener) = 0;
};

}  // namespace vocroz::video
