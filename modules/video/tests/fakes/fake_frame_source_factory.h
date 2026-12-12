// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の FrameSourceFactory。作ったソースを ID で引けるようにし、テストからフレームを置いたり
// 喪失を起こしたりできるようにする。ソースが破棄されたら一覧から外すので、破棄の時期も確かめられる。
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "vocroz/video/ports/frame_source_factory.h"

#include "fakes/fake_frame_source.h"

namespace vocroz::video {

/// FakeFrameSource を作る FrameSourceFactory。
/// スレッド安全性: テストのスレッドからだけ使う。
class FakeFrameSourceFactory final : public FrameSourceFactory {
public:
    [[nodiscard]] common::Result<std::unique_ptr<FrameSource>, VideoIoError> create(
        const VideoSource& source, const std::string& media_folder,
        FrameSourceListener& listener) override {
        created.push_back(source);
        media_folders.push_back(media_folder);
        if (const auto it = failures.find(source.id); it != failures.end()) {
            return common::make_unexpected(it->second);
        }
        return std::unique_ptr<FrameSource>(
            std::make_unique<TrackedSource>(*this, source.id, listener));
    }

    /// 生きているソース。なければ nullptr。
    [[nodiscard]] FakeFrameSource* source(const std::string& id) {
        const auto it = live_.find(id);
        return it == live_.end() ? nullptr : it->second;
    }

    /// ID ごとに、作る代わりに返す失敗。
    std::map<std::string, VideoIoError> failures;
    /// create() に渡されたソース（呼ばれた順）。
    std::vector<VideoSource> created;
    /// create() に渡されたメディアフォルダ（呼ばれた順）。
    std::vector<std::string> media_folders;

private:
    // 破棄されたら一覧から外す FakeFrameSource。
    class TrackedSource final : public FrameSource {
    public:
        TrackedSource(FakeFrameSourceFactory& owner, std::string id, FrameSourceListener& listener)
            : owner_(owner), id_(std::move(id)), inner_(id_, listener) {
            owner_.live_[id_] = &inner_;
        }
        ~TrackedSource() override {
            const auto it = owner_.live_.find(id_);
            if (it != owner_.live_.end() && it->second == &inner_) {
                owner_.live_.erase(it);
            }
        }
        TrackedSource(const TrackedSource&) = delete;
        TrackedSource& operator=(const TrackedSource&) = delete;

        [[nodiscard]] std::optional<FrameRef> latest_frame() override {
            return inner_.latest_frame();
        }

    private:
        FakeFrameSourceFactory& owner_;
        std::string id_;
        FakeFrameSource inner_;
    };

    std::map<std::string, FakeFrameSource*> live_;
};

}  // namespace vocroz::video
