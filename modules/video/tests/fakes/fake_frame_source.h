// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の FrameSource。テストが置いたフレームを最新のフレームとして返し、喪失を起こせる。
#pragma once

#include <optional>
#include <string>
#include <utility>

#include "vocroz/video/ports/frame_source.h"
#include "vocroz/video/ports/frame_source_listener.h"

namespace vocroz::video {

/// テストが push() したフレームのうち最新の 1 枚だけを返す（メールボックス）。
/// スレッド安全性: テストのスレッドからだけ使う。
class FakeFrameSource final : public FrameSource {
public:
    /// @param source_id 喪失を知らせるときのソースの ID
    /// @param listener  喪失を知らせる先。テストより長く生存すること
    FakeFrameSource(std::string source_id, FrameSourceListener& listener)
        : source_id_(std::move(source_id)), listener_(listener) {}

    [[nodiscard]] std::optional<FrameRef> latest_frame() override {
        return latest_;
    }

    /// 新しいフレームが届いた。前のフレームは捨てる。
    void push(FrameRef frame) {
        if (latest_) {
            ++replaced_;
        }
        latest_ = std::move(frame);
    }

    /// 対象が失われた。フレームを捨て、リスナーに知らせる。
    void lose() {
        latest_.reset();
        listener_.on_source_lost(source_id_);
    }

    /// 新しいフレームで捨てた古いフレームの数。
    [[nodiscard]] int replaced() const noexcept {
        return replaced_;
    }

private:
    std::string source_id_;
    FrameSourceListener& listener_;
    std::optional<FrameRef> latest_;
    int replaced_ = 0;
};

}  // namespace vocroz::video
