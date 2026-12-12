// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の Compositor。描いた内容を記録し、番号を振ったフレームを返す。
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "vocroz/video/ports/compositor.h"

#include "fakes/fake_frame_handle.h"

namespace vocroz::video {

/// compose() のたびに 1 から番号を振ったフレームを返す。failure があればそれを返す。
class FakeCompositor final : public Compositor {
public:
    [[nodiscard]] common::Result<FrameRef, VideoIoError> compose(
        const VideoCanvas& canvas, std::span<const ComposeItem> items) override {
        if (failure) {
            return common::make_unexpected(*failure);
        }
        last_items.assign(items.begin(), items.end());
        return make_fake_frame(++composed, canvas_size(canvas));
    }

    std::optional<VideoIoError> failure;
    /// 最後に描いたレイヤー。
    std::vector<ComposeItem> last_items;
    /// 合成した回数。
    std::uint64_t composed = 0;
};

}  // namespace vocroz::video
