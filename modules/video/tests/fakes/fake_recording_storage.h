// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の RecordingStorage。ファイルの中身と目印をメモリに持つ。
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

#include "vocroz/video/ports/recording_storage.h"

#include "fakes/fake_recording_file.h"

namespace vocroz::video {

/// パスごとのファイルの中身と、録画中の目印。
class FakeRecordingStorage final : public RecordingStorage {
public:
    [[nodiscard]] common::Result<std::unique_ptr<RecordingFile>, VideoIoError> create(
        const std::string& path) override {
        if (create_error) {
            return common::make_unexpected(*create_error);
        }
        if (files.contains(path)) {
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
        markers.insert(path);
        auto content = std::make_shared<FakeFileContent>();
        files[path] = content;
        auto file = std::make_unique<FakeRecordingFile>(content);
        file->capacity = capacity;
        file->fail_writes = fail_writes;
        return std::unique_ptr<RecordingFile>(std::move(file));
    }

    [[nodiscard]] common::Result<std::unique_ptr<RecordingFile>, VideoIoError> open(
        const std::string& path) override {
        const auto it = files.find(path);
        if (it == files.end()) {
            return common::make_unexpected(VideoIoError::kWriteFailed);
        }
        // 開き直したファイルは、閉じた印を外して読み書きできるようにする。
        it->second->closed = false;
        return std::unique_ptr<RecordingFile>(std::make_unique<FakeRecordingFile>(it->second));
    }

    [[nodiscard]] common::Result<void, VideoIoError> clear_marker(
        const std::string& path) override {
        markers.erase(path);
        return {};
    }

    /// パスごとのファイルの中身。
    std::map<std::string, std::shared_ptr<FakeFileContent>> files;
    /// 目印のあるパス。
    std::set<std::string> markers;
    /// create() が返す失敗。
    std::optional<VideoIoError> create_error;
    /// 作るファイルの容量（超えたら kDiskFull）。
    std::optional<std::size_t> capacity;
    /// 作るファイルへの書き込みを kWriteFailed にする。
    bool fail_writes = false;
};

}  // namespace vocroz::video
