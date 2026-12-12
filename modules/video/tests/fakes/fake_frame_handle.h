// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用のフレームの実体。テクスチャの代わりに番号だけを持ち、どのフレームが渡ったかを
// テストで見分けられるようにする。
#pragma once

#include <cstdint>
#include <memory>

#include "vocroz/video/frame_ref.h"

namespace vocroz::video {

/// 番号だけを持つフレームの実体。
class FakeFrameHandle final : public FrameHandle {
public:
    explicit FakeFrameHandle(std::uint64_t serial) : serial_(serial) {}

    [[nodiscard]] std::uint64_t serial() const noexcept {
        return serial_;
    }

private:
    std::uint64_t serial_;
};

/// 番号 serial の FakeFrameHandle を持つフレームを作る。
[[nodiscard]] inline FrameRef make_fake_frame(std::uint64_t serial, Size size,
                                              std::int64_t captured_qpc = 0) {
    return FrameRef{std::make_shared<const FakeFrameHandle>(serial), size, captured_qpc};
}

/// フレームの FakeFrameHandle の番号。FakeFrameHandle でなければ 0。
[[nodiscard]] inline std::uint64_t fake_frame_serial(const FrameRef& frame) {
    const auto* handle = dynamic_cast<const FakeFrameHandle*>(frame.handle.get());
    return handle == nullptr ? 0 : handle->serial();
}

}  // namespace vocroz::video
