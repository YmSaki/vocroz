// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_recording_storage.h の実装。

#include "win/win32_recording_storage.h"

#include <filesystem>
#include <utility>

#include <windows.h>
#include <winrt/base.h>

#include "vocroz/video/recording_paths.h"

#include "video_io_constants.h"
#include "win/win32_recording_file.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

std::filesystem::path to_path(const std::string& utf8) {
    return std::filesystem::path{std::u8string(utf8.begin(), utf8.end())};
}

winrt::file_handle open_file(const std::filesystem::path& path, DWORD disposition) {
    // 録画中もエクスプローラーなどが大きさを読めるように、読み取りの共有を許す。
    return winrt::file_handle{::CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                                            FILE_SHARE_READ, nullptr, disposition,
                                            FILE_ATTRIBUTE_NORMAL, nullptr)};
}

}  // namespace

common::Result<std::unique_ptr<video::RecordingFile>, VideoIoError> Win32RecordingStorage::create(
    const std::string& path) {
    const auto file_path = to_path(path);
    if (const auto available = free_bytes_of(file_path);
        available && *available < kMinRecordingFreeDiskBytes) {
        return common::make_unexpected(VideoIoError::kDiskFull);
    }
    // 同じ名前のファイルがあれば、目印に触らずに失敗にする（別の録画の目印を消さないため）。
    if (::GetFileAttributesW(file_path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    const auto marker_path = to_path(video::recording_marker_path(path));
    if (!open_file(marker_path, CREATE_ALWAYS)) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    auto file = open_file(file_path, CREATE_NEW);
    if (!file) {
        ::DeleteFileW(marker_path.c_str());
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    return std::unique_ptr<video::RecordingFile>{
        std::make_unique<Win32RecordingFile>(std::move(file), file_path)};
}

common::Result<std::unique_ptr<video::RecordingFile>, VideoIoError> Win32RecordingStorage::open(
    const std::string& path) {
    const auto file_path = to_path(path);
    auto file = open_file(file_path, OPEN_EXISTING);
    if (!file) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    return std::unique_ptr<video::RecordingFile>{
        std::make_unique<Win32RecordingFile>(std::move(file), file_path)};
}

common::Result<void, VideoIoError> Win32RecordingStorage::clear_marker(const std::string& path) {
    const auto marker_path = to_path(video::recording_marker_path(path));
    if (::DeleteFileW(marker_path.c_str()) == FALSE) {
        const DWORD error = ::GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
    }
    return {};
}

}  // namespace vocroz::video_io
