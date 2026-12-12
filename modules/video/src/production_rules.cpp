// SPDX-License-Identifier: AGPL-3.0-only
//
// production_rules.h の実装。

#include "production_rules.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "vocroz/video/constants.h"

namespace vocroz::video {
namespace {

bool is_identifier(std::string_view value) noexcept {
    return !value.empty() && value.size() <= kMaxCaptureIdentifierBytes;
}

bool in_range(double value, double min, double max) noexcept {
    return std::isfinite(value) && value >= min && value <= max;
}

}  // namespace

bool is_valid_id(std::string_view id, std::string_view prefix) noexcept {
    return id.size() > prefix.size() && id.size() <= kMaxVideoIdBytes && id.starts_with(prefix);
}

bool is_valid_name(std::string_view name) noexcept {
    return name.size() <= kMaxVideoNameBytes;
}

bool is_valid_still_image_path(std::string_view path) noexcept {
    if (!is_identifier(path) || path.front() == '/' || path.find('\\') != std::string_view::npos ||
        path.find(':') != std::string_view::npos) {
        return false;
    }
    std::size_t begin = 0;
    while (begin <= path.size()) {
        const std::size_t end = std::min(path.find('/', begin), path.size());
        const std::string_view element = path.substr(begin, end - begin);
        if (element.empty() || element == "." || element == "..") {
            return false;
        }
        begin = end + 1;
    }
    return true;
}

bool is_valid_source(const VideoSource& source) noexcept {
    if (!is_valid_id(source.id, kVideoSourceIdPrefix) || !is_valid_name(source.name)) {
        return false;
    }
    switch (source.kind) {
        case VideoSourceKind::kStillImage:
            return is_valid_still_image_path(source.still_image_path) &&
                   source.window_executable.empty() && source.window_title.empty() &&
                   source.display_device.empty();
        case VideoSourceKind::kWindow:
            // タイトルのないウィンドウは一覧に載せないので、タイトルも必須にする。
            return is_identifier(source.window_executable) && is_identifier(source.window_title) &&
                   source.still_image_path.empty() && source.display_device.empty();
        case VideoSourceKind::kDisplay:
            return is_identifier(source.display_device) && source.still_image_path.empty() &&
                   source.window_executable.empty() && source.window_title.empty();
    }
    return false;
}

bool is_valid_geometry(const LayerGeometry& geometry) noexcept {
    const Rect& r = geometry.rect;
    const CropInsets& c = geometry.crop;
    for (const double edge : {c.left, c.top, c.right, c.bottom}) {
        if (!in_range(edge, 0.0, 1.0)) {
            return false;
        }
    }
    return in_range(r.x, -kMaxLayerExtent, kMaxLayerExtent) &&
           in_range(r.y, -kMaxLayerExtent, kMaxLayerExtent) &&
           in_range(r.width, 0.0, kMaxLayerExtent) && r.width > 0.0 &&
           in_range(r.height, 0.0, kMaxLayerExtent) && r.height > 0.0 && c.left + c.right < 1.0 &&
           c.top + c.bottom < 1.0 && in_range(geometry.opacity, 0.0, 1.0);
}

}  // namespace vocroz::video
