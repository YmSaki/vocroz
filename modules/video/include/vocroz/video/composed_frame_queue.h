// SPDX-License-Identifier: AGPL-3.0-only
//
// 合成したフレームを合成スレッドからエンコードスレッドへ渡す待ち行列
// （docs/adr/0046-video-architecture.md の「フレームを捨てる規則」）。
// 長さは FrameDropPolicy::kEncoderQueueFrames（2 フレーム）で、いっぱいなら合成したフレームを
// 捨てる（コンテナでは直前のフレームの長さを延ばす）。合成スレッドは、エンコードスレッドが
// 待ち行列を触っている間も待たずに、そのフレームを捨てる（try_lock）。
// エンコードスレッド（録画 V7、外部出力 V8）が使っている間だけ開き、閉じている間は入れない。
// 映像を録画も送信もしていないときに、合成したフレームを溜めないため。
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>

#include "vocroz/video/frame_drop_policy.h"
#include "vocroz/video/frame_ref.h"

namespace vocroz::video {

/// 合成したフレーム 1 枚。
struct ComposedFrame {
    FrameRef frame;
    /// 合成の周期の時刻（QPC）。エンコードスレッドが SampleClockMapper でサンプル位置に写して
    /// タイムスタンプにする。
    std::int64_t compose_qpc = 0;
};

/// 合成したフレームの待ち行列。
/// スレッド安全性: try_push() は合成スレッドから、pop()、open()、close() はエンコードスレッド
/// （か、それを開け閉めするコントロールスレッド）から呼ぶ。is_open() はどのスレッドからも呼べる。
class ComposedFrameQueue {
public:
    /// 受け付けを始める。
    void open();

    /// 受け付けをやめ、残っているフレームを捨てる。
    void close();

    /// 開いていれば true。
    [[nodiscard]] bool is_open() const noexcept {
        return open_.load(std::memory_order_acquire);
    }

    /// フレームを入れる。待たない。
    /// @return 入れたら true。閉じている、いっぱい、相手が触っている最中なら false（捨てた）
    [[nodiscard]] bool try_push(ComposedFrame frame);

    /// 最も古いフレームを取り出す。
    /// @return 空なら std::nullopt
    [[nodiscard]] std::optional<ComposedFrame> pop();

    /// 入っているフレームの数。
    [[nodiscard]] std::size_t size();

private:
    std::atomic<bool> open_{false};
    std::mutex mutex_;
    std::array<std::optional<ComposedFrame>, FrameDropPolicy::kEncoderQueueFrames> slots_;
    std::size_t head_ = 0;
    std::size_t count_ = 0;
};

}  // namespace vocroz::video
