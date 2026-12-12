// SPDX-License-Identifier: AGPL-3.0-only
//
// 名前付きの共有オブジェクト（共有メモリと合図）の名前の規則。Windows と POSIX の実装で同じ規則を
// 使い、OS ごとの接頭辞（Local\\ や /）を付ける前の名前を確かめる。
#pragma once

#include <cstddef>
#include <string_view>

namespace vocroz::plugin_host::detail {

/// 名前の長さの上限。POSIX の名前（NAME_MAX）と Windows のオブジェクト名の両方に余裕で収まる長さ。
inline constexpr std::size_t kMaxSharedObjectNameBytes = 64;

/// 名前が英数字、'-'、'_' の 1〜kMaxSharedObjectNameBytes 文字なら true を返す。
/// 区切り文字（'/'、'\\'）を含む名前で、別の名前空間のオブジェクトを開かないため。
/// スレッド安全性: 純粋関数。
[[nodiscard]] bool is_valid_shared_object_name(std::string_view name) noexcept;

}  // namespace vocroz::plugin_host::detail
