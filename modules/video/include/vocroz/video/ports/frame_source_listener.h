// SPDX-License-Identifier: AGPL-3.0-only
//
// ソースの喪失をアダプターからドメインへ知らせるリスナー（docs/adr/0046-video-architecture.md）。
// アダプターは知らせるだけにし、ほかの対象へ切り替えるなどの判断はしない。
#pragma once

#include <string>

namespace vocroz::video {

/// ソースの喪失の通知を受け取る。pa-video の VideoPipeline が実装する。
class FrameSourceListener {
public:
    virtual ~FrameSourceListener() = default;

    /// 対象が失われた（ウィンドウが閉じた、モニターが外れた、静止画を読めない）。
    /// @param source_id ソースの ID
    /// スレッド安全性: OS のスレッドプールを含むどのスレッドからも呼ばれる。実装は受け取った通知を
    /// コントロールスレッドへ移してから扱う。
    virtual void on_source_lost(const std::string& source_id) = 0;
};

}  // namespace vocroz::video
