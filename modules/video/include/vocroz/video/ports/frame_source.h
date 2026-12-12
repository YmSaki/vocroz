// SPDX-License-Identifier: AGPL-3.0-only
//
// 1 つのソースの最新のフレームを渡すポート。video-io の WgcFrameSource と WicStillImageSource が
// 実装する（docs/adr/0046-video-architecture.md）。
// ソースごとに最新のフレームを 1 枚だけ持ち（メールボックス）、合成が遅れても古いフレームを
// 溜めない。対象の喪失は FrameSourceListener で知らせる。
#pragma once

#include <optional>

#include "vocroz/video/frame_ref.h"

namespace vocroz::video {

/// 1 つのソースの最新のフレーム。
class FrameSource {
public:
    virtual ~FrameSource() = default;

    /// 最新のフレームを返す。待たない。
    /// @return まだ 1 枚も届いていないか、対象が失われていれば std::nullopt
    /// スレッド安全性: pa-video の合成スレッドから呼ぶ。到着（OS のスレッドプール）と並行して
    /// 呼ばれても安全であること。
    [[nodiscard]] virtual std::optional<FrameRef> latest_frame() = 0;
};

}  // namespace vocroz::video
