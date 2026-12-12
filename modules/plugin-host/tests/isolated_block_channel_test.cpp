// SPDX-License-Identifier: AGPL-3.0-only
//
// IsolatedBlockChannel の作成と接続の検証。

#include "vocroz/plugin_host/isolated_block_channel.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include <gtest/gtest.h>

#include "fakes/fake_shared_block_memory.h"
#include "wire/isolated_block_layout.h"

namespace vocroz::plugin_host {
namespace {

TEST(IsolatedBlockChannelTest, AttachesToChannelCreatedInSameMemory) {
    FakeSharedBlockMemory memory(IsolatedBlockChannel::required_bytes());
    ASSERT_TRUE(IsolatedBlockChannel::create(memory.bytes()).has_value());
    EXPECT_TRUE(IsolatedBlockChannel::attach(memory.bytes()).has_value());
}

TEST(IsolatedBlockChannelTest, RejectsTooSmallMemory) {
    FakeSharedBlockMemory memory(IsolatedBlockChannel::required_bytes());
    const auto small = memory.bytes().first(IsolatedBlockChannel::required_bytes() - 1);
    EXPECT_EQ(IsolatedBlockChannel::create(small).error(), IsolatedBlockError::kTooSmall);
    EXPECT_EQ(IsolatedBlockChannel::attach(small).error(), IsolatedBlockError::kTooSmall);
}

TEST(IsolatedBlockChannelTest, RejectsMisalignedMemory) {
    FakeSharedBlockMemory memory(IsolatedBlockChannel::required_bytes() + 8);
    const auto shifted = memory.bytes().subspan(8);
    EXPECT_EQ(IsolatedBlockChannel::create(shifted).error(), IsolatedBlockError::kMisaligned);
}

TEST(IsolatedBlockChannelTest, DoesNotAttachBeforeCreation) {
    FakeSharedBlockMemory memory(IsolatedBlockChannel::required_bytes());
    std::fill(memory.bytes().begin(), memory.bytes().end(), std::byte{0});
    EXPECT_EQ(IsolatedBlockChannel::attach(memory.bytes()).error(),
              IsolatedBlockError::kIncompatible);
}

TEST(IsolatedBlockChannelTest, DoesNotAttachToDifferentLayoutVersion) {
    FakeSharedBlockMemory memory(IsolatedBlockChannel::required_bytes());
    ASSERT_TRUE(IsolatedBlockChannel::create(memory.bytes()).has_value());
    auto* header = reinterpret_cast<wire::IsolatedBlockHeader*>(memory.bytes().data());
    header->layout_version = kIsolatedLayoutVersion + 1;
    EXPECT_EQ(IsolatedBlockChannel::attach(memory.bytes()).error(),
              IsolatedBlockError::kIncompatible);
}

TEST(IsolatedBlockChannelTest, DoesNotAttachToDifferentBlockSize) {
    FakeSharedBlockMemory memory(IsolatedBlockChannel::required_bytes());
    ASSERT_TRUE(IsolatedBlockChannel::create(memory.bytes()).has_value());
    auto* header = reinterpret_cast<wire::IsolatedBlockHeader*>(memory.bytes().data());
    header->max_frames = static_cast<std::uint32_t>(kIsolatedMaxFrames * 2);
    EXPECT_EQ(IsolatedBlockChannel::attach(memory.bytes()).error(),
              IsolatedBlockError::kIncompatible);
}

}  // namespace
}  // namespace vocroz::plugin_host
