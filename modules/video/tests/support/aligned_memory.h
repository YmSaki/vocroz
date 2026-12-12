// SPDX-License-Identifier: AGPL-3.0-only
//
// テスト用の、共有メモリの代わりのメモリ。共有メモリのマッピングはページの境界から始まるので、
// テストでもキャッシュラインの境界にそろえた範囲を渡す。
#pragma once

#include <cstddef>
#include <memory>
#include <new>
#include <span>

namespace vocroz::video::testing {

/// キャッシュラインの境界から始まる、ゼロで埋めたメモリ。
class AlignedMemory {
public:
    explicit AlignedMemory(std::size_t bytes)
        : bytes_(bytes),
          data_(static_cast<std::byte*>(::operator new[](bytes, std::align_val_t{kAlignment}))) {
        std::fill_n(data_.get(), bytes_, std::byte{0});
    }

    [[nodiscard]] std::span<std::byte> span() noexcept {
        return {data_.get(), bytes_};
    }

private:
    static constexpr std::size_t kAlignment = 64;

    struct Deleter {
        void operator()(std::byte* p) const noexcept {
            ::operator delete[](p, std::align_val_t{kAlignment});
        }
    };

    std::size_t bytes_;
    std::unique_ptr<std::byte[], Deleter> data_;
};

}  // namespace vocroz::video::testing
