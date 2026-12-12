// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の RecordingFile。書いたバイト列をメモリに持つ。
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "vocroz/video/ports/recording_file.h"

namespace vocroz::video {

/// メモリ上のファイルの中身。ファイルを閉じた後もテストから見られるよう、共有で持つ。
struct FakeFileContent {
    std::vector<std::uint8_t> bytes;
    bool closed = false;
};

/// メモリ上のファイル。capacity を超える書き込みは kDiskFull にする（容量不足の模擬）。
/// fail_writes を true にすると書き込みを kWriteFailed にする。
class FakeRecordingFile final : public RecordingFile {
public:
    FakeRecordingFile() : content_(std::make_shared<FakeFileContent>()) {}
    explicit FakeRecordingFile(std::shared_ptr<FakeFileContent> content)
        : content_(std::move(content)) {}

    [[nodiscard]] common::Result<void, VideoIoError> write(
        std::span<const std::uint8_t> bytes) override {
        if (closed() || fail_writes) {
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
        if (capacity && content_->bytes.size() + bytes.size() > *capacity) {
            return common::make_unexpected(VideoIoError::kDiskFull);
        }
        content_->bytes.insert(content_->bytes.end(), bytes.begin(), bytes.end());
        return {};
    }

    [[nodiscard]] common::Result<std::uint64_t, VideoIoError> size() override {
        if (closed()) {
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
        return static_cast<std::uint64_t>(content_->bytes.size());
    }

    [[nodiscard]] common::Result<void, VideoIoError> read(std::uint64_t offset,
                                                          std::span<std::uint8_t> out) override {
        const auto& bytes = content_->bytes;
        if (closed() || offset > bytes.size() || out.size() > bytes.size() - offset) {
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
        std::memcpy(out.data(), bytes.data() + offset, out.size());
        return {};
    }

    [[nodiscard]] common::Result<void, VideoIoError> truncate(std::uint64_t size) override {
        if (closed() || size > content_->bytes.size()) {
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
        content_->bytes.resize(static_cast<std::size_t>(size));
        return {};
    }

    [[nodiscard]] common::Result<void, VideoIoError> close() override {
        content_->closed = true;
        return {};
    }

    /// 書いたバイト列。
    [[nodiscard]] const std::vector<std::uint8_t>& bytes() const noexcept {
        return content_->bytes;
    }

    /// 閉じた。
    [[nodiscard]] bool closed() const noexcept {
        return content_->closed;
    }

    std::optional<std::size_t> capacity;
    bool fail_writes = false;

private:
    std::shared_ptr<FakeFileContent> content_;
};

}  // namespace vocroz::video
