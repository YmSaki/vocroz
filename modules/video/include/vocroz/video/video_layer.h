// SPDX-License-Identifier: AGPL-3.0-only
//
// シーンのレイヤー（ソース 1 つの配置）の値型。
#pragma once

#include <string>

#include "vocroz/video/geometry.h"

namespace vocroz::video {

/// レイヤーの配置。
struct LayerGeometry {
    /// キャンバスの中の位置と大きさ（キャンバスの幅と高さを 1 とする相対値）。既定は全面。
    Rect rect{0.0, 0.0, 1.0, 1.0};
    /// ソースのフレームから切り取る量。
    CropInsets crop;
    /// 不透明度（0〜1）。0 は描かない。
    double opacity = 1.0;

    friend bool operator==(const LayerGeometry&, const LayerGeometry&) = default;
};

/// シーンのレイヤー 1 つ。
struct VideoLayer {
    /// UI が振る ID（"layer-" で始まる）。すべてのシーンを通して一意にする。
    std::string id;
    /// 描くソースの ID。
    std::string source_id;
    LayerGeometry geometry;

    friend bool operator==(const VideoLayer&, const VideoLayer&) = default;
};

}  // namespace vocroz::video
