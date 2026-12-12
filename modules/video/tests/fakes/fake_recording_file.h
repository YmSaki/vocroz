// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の RecordingFile。書いたバイト列をメモリに持つ。
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "vocroz/video/ports/recording_file.h"

namespace vocroz::video {

/// メモリ上のファイル。capacity を超える書き込みは kWriteFailed にする（容量不足の模擬）。
class FakeRecordingFile final : public RecordingFile {
public:
    [[nodiscard]] common::Result<void, VideoIoError> write(
        std::span<const std::uint8_t> bytes) override {
        if (closed || (capacity && bytes_.size() + bytes.size() > *capacity)) {
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
        bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
        return {};
    }

    [[nodiscard]] common::Result<void, VideoIoError> truncate(std::uint64_t size) override {
        if (closed || size > bytes_.size()) {
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
        bytes_.resize(static_cast<std::size_t>(size));
        return {};
    }

    [[nodiscard]] common::Result<void, VideoIoError> close() override {
        closed = true;
        return {};
    }

    /// 書いたバイト列。
    [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept {
        return bytes_;
    }

    std::optional<std::size_t> capacity;
    bool closed = false;

private:
    std::vector<std::uint8_t> bytes_;
};

}  // namespace vocroz::video
