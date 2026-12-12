// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の SharedBlockMemory。プロセスの中のメモリを、キャッシュラインの境界にそろえて貸す。
// pa-engine 側とホスト側の両方に同じ範囲を渡して、1 つのプロセスの中で受け渡しを試す。
#pragma once

#include <cstddef>
#include <memory>
#include <new>
#include <span>

#include "vocroz/plugin_host/ports/shared_block_memory.h"

namespace vocroz::plugin_host {

/// プロセスの中のメモリ。
class FakeSharedBlockMemory final : public SharedBlockMemory {
public:
    /// @param bytes 大きさ
    explicit FakeSharedBlockMemory(std::size_t bytes)
        : data_(static_cast<std::byte*>(::operator new(bytes, std::align_val_t{kAlignment}))),
          size_(bytes) {}

    ~FakeSharedBlockMemory() override {
        ::operator delete(data_, std::align_val_t{kAlignment});
    }

    FakeSharedBlockMemory(const FakeSharedBlockMemory&) = delete;
    FakeSharedBlockMemory& operator=(const FakeSharedBlockMemory&) = delete;

    [[nodiscard]] std::span<std::byte> bytes() const noexcept override {
        return {data_, size_};
    }

private:
    static constexpr std::size_t kAlignment = 4096;
    std::byte* data_;
    std::size_t size_;
};

}  // namespace vocroz::plugin_host
