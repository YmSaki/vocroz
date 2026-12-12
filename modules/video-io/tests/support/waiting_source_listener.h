// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用: OS のスレッドプールから届く喪失の通知を記録し、届くまで待てる FrameSourceListener。
// video のフェイク（FakeFrameSourceListener）は 1 つのスレッドで使う前提なので、ここでは別に持つ。
#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

#include "vocroz/video/ports/frame_source_listener.h"

namespace vocroz::video_io::test {

/// 喪失の通知を記録する。
class WaitingSourceListener final : public video::FrameSourceListener {
public:
    void on_source_lost(const std::string& source_id) override {
        {
            const std::scoped_lock lock(mutex_);
            lost_.push_back(source_id);
        }
        changed_.notify_all();
    }

    /// 通知が count 件届くまで、最大 timeout 待つ。
    /// @return 届いた通知（知らされた順）
    std::vector<std::string> wait_for(std::size_t count, std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        changed_.wait_for(lock, timeout, [&] { return lost_.size() >= count; });
        return lost_;
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<std::string> lost_;
};

}  // namespace vocroz::video_io::test
