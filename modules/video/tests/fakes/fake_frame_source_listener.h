// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の FrameSourceListener。知らされた喪失を順に記録する。
#pragma once

#include <string>
#include <vector>

#include "vocroz/video/ports/frame_source_listener.h"

namespace vocroz::video {

/// 知らされたソースの ID を記録する。
class FakeFrameSourceListener final : public FrameSourceListener {
public:
    void on_source_lost(const std::string& source_id) override {
        lost.push_back(source_id);
    }

    /// 喪失を知らされたソースの ID（知らされた順）。
    std::vector<std::string> lost;
};

}  // namespace vocroz::video
