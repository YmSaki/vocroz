// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の CaptureTargetCatalog。テストが置いた一覧か失敗を返す。
#pragma once

#include <optional>
#include <vector>

#include "vocroz/video/ports/capture_target_catalog.h"

namespace vocroz::video {

/// targets を返す。failure があればそれを返す。
class FakeCaptureTargetCatalog final : public CaptureTargetCatalog {
public:
    [[nodiscard]] common::Result<std::vector<CaptureTarget>, VideoIoError> list_targets() override {
        if (failure) {
            return common::make_unexpected(*failure);
        }
        return targets;
    }

    std::vector<CaptureTarget> targets;
    std::optional<VideoIoError> failure;
};

}  // namespace vocroz::video
