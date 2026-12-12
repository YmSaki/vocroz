// SPDX-License-Identifier: AGPL-3.0-only
//
// テストで使う共有オブジェクトの名前を作る。並列に動くテストや、前に落ちたテストの残りと
// 名前が重ならないよう、乱数を含める。
#pragma once

#include <cstdint>
#include <random>
#include <string>

namespace vocroz::plugin_host {

/// テスト用の一意な名前を返す。
inline std::string unique_object_name(const std::string& prefix) {
    std::random_device device;
    const std::uint64_t value = (static_cast<std::uint64_t>(device()) << 32U) | device();
    return "test-" + prefix + "-" + std::to_string(value);
}

}  // namespace vocroz::plugin_host
