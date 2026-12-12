// SPDX-License-Identifier: AGPL-3.0-only
//
// フレームの不透明なハンドル。キャプチャ、合成、エンコードのアダプター（video-io）は同じ D3D11 の
// デバイスとテクスチャを共有するが、ドメインのポートにはテクスチャの型を出さない
// （docs/adr/0046-video-architecture.md）。アダプターは FrameHandle を継承した型にテクスチャを
// 持たせ、ドメインは大きさと時刻だけを見て受け渡す。
#pragma once

#include <cstdint>
#include <memory>

#include "vocroz/video/geometry.h"

namespace vocroz::video {

/// アダプターがフレームの実体（テクスチャなど）を持たせる基底。
class FrameHandle {
public:
    virtual ~FrameHandle() = default;
    FrameHandle() = default;
    FrameHandle(const FrameHandle&) = delete;
    FrameHandle& operator=(const FrameHandle&) = delete;
};

/// フレーム 1 枚の参照。コピーしても実体は共有する（最後の参照が消えたら実体を返す）。
struct FrameRef {
    /// 実体。アダプターだけが中身を知る。
    std::shared_ptr<const FrameHandle> handle;
    /// フレームの画素の大きさ。
    Size size;
    /// 取り込んだ時刻（QPC）。ソースの古さの判定にだけ使い、タイムスタンプには使わない
    /// （タイムスタンプは合成した時刻を SampleClockMapper で写して決める）。
    std::int64_t captured_qpc = 0;
};

}  // namespace vocroz::video
