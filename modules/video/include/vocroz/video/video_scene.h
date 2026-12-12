// SPDX-License-Identifier: AGPL-3.0-only
//
// シーン（レイヤーの重なり）の値型。
#pragma once

#include <string>
#include <vector>

#include "vocroz/video/video_layer.h"

namespace vocroz::video {

/// シーン 1 つ。
struct VideoScene {
    /// UI が振る ID（"scene-" で始まる）。
    std::string id;
    /// 表示名。
    std::string name;
    /// 奥から手前の順（Z-order）。後ろの要素ほど手前に描く。
    std::vector<VideoLayer> layers;

    friend bool operator==(const VideoScene&, const VideoScene&) = default;
};

}  // namespace vocroz::video
