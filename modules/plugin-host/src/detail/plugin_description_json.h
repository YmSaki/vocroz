// SPDX-License-Identifier: AGPL-3.0-only
//
// プラグインの記述（session::PluginDescription）の JSON の形。スキャン結果（pa-plugin-scanner）と
// 読み込みの依頼（pa-plugin-host）の両方が同じ形で記述を運ぶので、1 か所にまとめる。
#pragma once

#include <optional>

#include <nlohmann/json.hpp>

#include "vocroz/session/plugin_description.h"

namespace vocroz::plugin_host::detail {

/// 記述を読めなかった理由。
enum class DescriptionJsonError {
    kMissingField,  ///< 必須のフィールドがないか、型が違う
    kInvalidValue,  ///< 値が範囲外（文字列が長すぎる、チャンネル数が多すぎる、識別子が空）
};

/// 記述を JSON のオブジェクトにする。
/// @param description 記述
/// @return JSON のオブジェクト
/// スレッド安全性: 純粋関数。
[[nodiscard]] nlohmann::json description_to_json(const session::PluginDescription& description);

/// JSON のオブジェクトを検証して記述にする。
/// @param object 別のプロセスが書いた JSON の値
/// @param out    読めたら記述を入れる
/// @return 読めたら std::nullopt、読めなければ理由
/// スレッド安全性: 純粋関数。
[[nodiscard]] std::optional<DescriptionJsonError> description_from_json(
    const nlohmann::json& object, session::PluginDescription& out);

}  // namespace vocroz::plugin_host::detail
