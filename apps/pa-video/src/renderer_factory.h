// SPDX-License-Identifier: AGPL-3.0-only
//
// 合成の部品（Compositor と PreviewEncoder）を GPU のデバイスごと作るポート
// （docs/adr/0046-video-architecture.md の「GPU 合成」）。pa-video のコンポジションルートが
// video-io で実装する（win/video_io_devices）。
// VideoProcessRuntime は、起動したときと、デバイスが失われたとき（VideoPipeline::device_lost()）に
// これを呼んで部品を作り直す。作れなければ間をおいて作り直す。
#pragma once

#include <optional>

#include "vocroz/video/video_pipeline.h"

namespace vocroz::pa_video {

/// 合成の部品の作成。
class RendererFactory {
public:
    virtual ~RendererFactory() = default;

    /// GPU のデバイスを作り直し、その上に合成の部品を作る。以後に作るソース
    /// （FrameSourceFactory）も新しいデバイスを使う。
    /// @return 部品。デバイスを作れなければ std::nullopt
    /// スレッド安全性: pa-video のコントロールスレッドから呼ぶ。
    [[nodiscard]] virtual std::optional<video::VideoPipeline::Renderer> create_renderer() = 0;
};

}  // namespace vocroz::pa_video
