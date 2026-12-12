// SPDX-License-Identifier: AGPL-3.0-only
//
// 合成したフレームの待ち行列（ComposedFrameQueue）の単体テスト。

#include "vocroz/video/composed_frame_queue.h"

#include <gtest/gtest.h>

#include "fakes/fake_frame_handle.h"

namespace vocroz::video {
namespace {

ComposedFrame frame(std::uint64_t serial) {
    return ComposedFrame{make_fake_frame(serial, {1920, 1080}),
                         static_cast<std::int64_t>(serial) * 100};
}

TEST(ComposedFrameQueueTest, RefusesFramesWhileClosed) {
    ComposedFrameQueue queue;
    EXPECT_FALSE(queue.is_open());
    EXPECT_FALSE(queue.try_push(frame(1)));
    EXPECT_EQ(queue.size(), 0U);
}

TEST(ComposedFrameQueueTest, HoldsTwoFramesInOrderAndDropsWhenFull) {
    ComposedFrameQueue queue;
    queue.open();
    EXPECT_TRUE(queue.try_push(frame(1)));
    EXPECT_TRUE(queue.try_push(frame(2)));
    EXPECT_FALSE(queue.try_push(frame(3)));
    auto first = queue.pop();
    ASSERT_TRUE(first);
    EXPECT_EQ(fake_frame_serial(first->frame), 1U);
    EXPECT_EQ(first->compose_qpc, 100);
    // 1 枚空けば、また入る。順序は保つ。
    EXPECT_TRUE(queue.try_push(frame(4)));
    EXPECT_EQ(fake_frame_serial(queue.pop()->frame), 2U);
    EXPECT_EQ(fake_frame_serial(queue.pop()->frame), 4U);
    EXPECT_FALSE(queue.pop());
}

TEST(ComposedFrameQueueTest, CloseDropsRemainingFrames) {
    ComposedFrameQueue queue;
    queue.open();
    ASSERT_TRUE(queue.try_push(frame(1)));
    queue.close();
    EXPECT_FALSE(queue.pop());
    EXPECT_FALSE(queue.try_push(frame(2)));
}

}  // namespace
}  // namespace vocroz::video
