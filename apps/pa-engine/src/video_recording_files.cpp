// SPDX-License-Identifier: AGPL-3.0-only
//
// video_recording_files.h の実装。

#include "video_recording_files.h"

#include <algorithm>
#include <filesystem>
#include <string_view>
#include <system_error>

#include "vocroz/video/recording_paths.h"

#include "engine_recorder.h"
#include "utf8_path.h"

namespace vocroz::engine {

common::Result<session::VideoRecordingTarget, control_protocol::VideoRecorderResult>
make_video_recording_target(const std::string& media_folder,
                            std::chrono::system_clock::time_point now) {
    if (media_folder.empty()) {
        return common::make_unexpected(control_protocol::VideoRecorderResult::kFolderUnavailable);
    }
    auto take = create_take_folder(utf8_path(media_folder), now);
    if (!take) {
        return common::make_unexpected(control_protocol::VideoRecorderResult::kFolderUnavailable);
    }
    std::error_code error;
    auto folder = std::filesystem::absolute(take.value(), error);
    if (error) {
        folder = take.value();
    }
    const auto file = folder / utf8_path(video::kRecordingFileName);
    session::VideoRecordingTarget target{path_utf8(folder.filename()), path_utf8(file)};
    if (!video::is_valid_recording_path(target.path)) {
        // パスが長すぎて pa-video が受け付けない。空のテイクのフォルダは残さない。
        std::filesystem::remove(folder, error);
        return common::make_unexpected(control_protocol::VideoRecorderResult::kFolderUnavailable);
    }
    return target;
}

std::vector<std::string> find_interrupted_recordings(const std::string& media_folder) {
    std::vector<std::string> found;
    if (media_folder.empty()) {
        return found;
    }
    const std::string marker_name =
        std::string(video::kRecordingFileName) + std::string(video::kRecordingMarkerSuffix);
    std::error_code error;
    const auto root = std::filesystem::absolute(utf8_path(media_folder), error);
    if (error) {
        return found;
    }
    std::filesystem::directory_iterator it(root, error);
    if (error) {
        return found;
    }
    for (const std::filesystem::directory_iterator end; it != end; it.increment(error)) {
        if (error) {
            break;
        }
        std::error_code entry_error;
        if (!it->is_directory(entry_error)) {
            continue;
        }
        const auto marker = it->path() / utf8_path(marker_name);
        if (!std::filesystem::is_regular_file(marker, entry_error)) {
            continue;
        }
        auto path = video::recording_path_of_marker(path_utf8(marker));
        if (video::is_valid_recording_path(path)) {
            found.push_back(std::move(path));
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

}  // namespace vocroz::engine
