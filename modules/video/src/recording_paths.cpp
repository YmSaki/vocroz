// SPDX-License-Identifier: AGPL-3.0-only
//
// recording_paths.h の実装。

#include "vocroz/video/recording_paths.h"

namespace vocroz::video {

bool is_valid_recording_path(std::string_view path) noexcept {
    return path.size() > kRecordingExtension.size() && path.size() <= kMaxRecordingPathBytes &&
           path.find('\0') == std::string_view::npos && path.ends_with(kRecordingExtension);
}

std::string recording_marker_path(std::string_view recording_path) {
    std::string marker(recording_path);
    marker += kRecordingMarkerSuffix;
    return marker;
}

std::string recording_path_of_marker(std::string_view marker_path) {
    if (!marker_path.ends_with(kRecordingMarkerSuffix)) {
        return {};
    }
    const auto path = marker_path.substr(0, marker_path.size() - kRecordingMarkerSuffix.size());
    return is_valid_recording_path(path) ? std::string(path) : std::string{};
}

}  // namespace vocroz::video
