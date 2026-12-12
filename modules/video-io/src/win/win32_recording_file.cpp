// SPDX-License-Identifier: AGPL-3.0-only
//
// win32_recording_file.h の実装。

#include "win/win32_recording_file.h"

#include <algorithm>
#include <limits>
#include <utility>

#include "video_io_constants.h"

namespace vocroz::video_io {
namespace {

using video::VideoIoError;

// WriteFile と ReadFile の 1 回の大きさの上限（DWORD に収める）。
constexpr std::uint64_t kMaxIoBytes = std::numeric_limits<DWORD>::max();

bool seek(HANDLE file, std::uint64_t offset, DWORD method) noexcept {
    LARGE_INTEGER distance{};
    distance.QuadPart = static_cast<LONGLONG>(offset);
    return ::SetFilePointerEx(file, distance, nullptr, method) != FALSE;
}

}  // namespace

std::optional<std::uint64_t> free_bytes_of(const std::filesystem::path& path) {
    ULARGE_INTEGER available{};
    // ファイルのあるフォルダで調べる（ファイルのパスはまだないことがある）。
    if (::GetDiskFreeSpaceExW(path.parent_path().c_str(), &available, nullptr, nullptr) == FALSE) {
        return std::nullopt;
    }
    return available.QuadPart;
}

Win32RecordingFile::Win32RecordingFile(winrt::file_handle file, std::filesystem::path path)
    : file_(std::move(file)), path_(std::move(path)) {}

common::Result<void, VideoIoError> Win32RecordingFile::write(std::span<const std::uint8_t> bytes) {
    if (!file_) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    // 空きを調べられなければ書く（調べられないことで録画を止めない。音声の録音と同じ）。
    if (const auto available = free_bytes_of(path_);
        available &&
        (*available < bytes.size() || *available - bytes.size() < kMinRecordingFreeDiskBytes)) {
        return common::make_unexpected(VideoIoError::kDiskFull);
    }
    // 復旧で開き直したファイルにも、必ず末尾に書き足す。
    if (!seek(file_.get(), 0, FILE_END)) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    while (!bytes.empty()) {
        const auto chunk = static_cast<DWORD>(std::min<std::uint64_t>(bytes.size(), kMaxIoBytes));
        DWORD written = 0;
        if (::WriteFile(file_.get(), bytes.data(), chunk, &written, nullptr) == FALSE ||
            written == 0) {
            return common::make_unexpected(::GetLastError() == ERROR_DISK_FULL
                                               ? VideoIoError::kDiskFull
                                               : VideoIoError::kWriteFailed);
        }
        bytes = bytes.subspan(written);
    }
    return {};
}

common::Result<std::uint64_t, VideoIoError> Win32RecordingFile::size() {
    LARGE_INTEGER size{};
    if (!file_ || ::GetFileSizeEx(file_.get(), &size) == FALSE) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    return static_cast<std::uint64_t>(size.QuadPart);
}

common::Result<void, VideoIoError> Win32RecordingFile::read(std::uint64_t offset,
                                                            std::span<std::uint8_t> out) {
    if (!file_ || !seek(file_.get(), offset, FILE_BEGIN)) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    while (!out.empty()) {
        const auto chunk = static_cast<DWORD>(std::min<std::uint64_t>(out.size(), kMaxIoBytes));
        DWORD read = 0;
        if (::ReadFile(file_.get(), out.data(), chunk, &read, nullptr) == FALSE || read == 0) {
            // 末尾を超えた読み込みも失敗にする（呼び出し側は大きさの中だけを読む）。
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
        out = out.subspan(read);
    }
    return {};
}

common::Result<void, VideoIoError> Win32RecordingFile::truncate(std::uint64_t size) {
    if (!file_ || !seek(file_.get(), size, FILE_BEGIN) || ::SetEndOfFile(file_.get()) == FALSE) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    return {};
}

common::Result<void, VideoIoError> Win32RecordingFile::close() {
    if (!file_) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    if (::CloseHandle(file_.detach()) == FALSE) {
        return common::make_unexpected(VideoIoError::kWriteFailed);
    }
    return {};
}

}  // namespace vocroz::video_io
