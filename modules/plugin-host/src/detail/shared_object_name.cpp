// SPDX-License-Identifier: AGPL-3.0-only
//
// 名前付きの共有オブジェクトの名前の規則の実装。

#include "detail/shared_object_name.h"

#include <algorithm>

namespace vocroz::plugin_host::detail {

bool is_valid_shared_object_name(std::string_view name) noexcept {
    if (name.empty() || name.size() > kMaxSharedObjectNameBytes) {
        return false;
    }
    return std::all_of(name.begin(), name.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '-' || c == '_';
    });
}

}  // namespace vocroz::plugin_host::detail
