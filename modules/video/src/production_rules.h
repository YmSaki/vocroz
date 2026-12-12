// SPDX-License-Identifier: AGPL-3.0-only
//
// ソース、レイヤー、シーンの値の規則（ID の形式、文字列の長さ、配置の範囲）。
// VideoProduction が編集と復元の両方で同じ規則を使うよう、ここ 1 か所に置く。
// どれも単独の値だけを見る。ID の重複や参照先の有無のような、ほかの値との関係は
// VideoProduction が確かめる。
#pragma once

#include <string_view>

#include "vocroz/video/video_layer.h"
#include "vocroz/video/video_source.h"

namespace vocroz::video {

/// prefix で始まり、その後ろに 1 文字以上あり、kMaxVideoIdBytes 以下の ID なら true。
/// 使える文字は control-protocol のデコーダーが確かめている。
[[nodiscard]] bool is_valid_id(std::string_view id, std::string_view prefix) noexcept;

/// 表示名として使えるなら true（kMaxVideoNameBytes 以下。空も可）。
[[nodiscard]] bool is_valid_name(std::string_view name) noexcept;

/// 静止画の相対パスとして使えるなら true。空でなく、絶対パス、ドライブ名、"\"、"." と ".." の
/// 要素、空の要素を含まない。メディアフォルダの外を指させないため（任意のパスを UI から
/// 受け取らない。docs/adr/0046-video-architecture.md）。
[[nodiscard]] bool is_valid_still_image_path(std::string_view path) noexcept;

/// ソースの値が規則に合うなら true。ID、名前、種類に合った識別子があること、種類に関係のない
/// 識別子の欄が空であること。
[[nodiscard]] bool is_valid_source(const VideoSource& source) noexcept;

/// レイヤーの配置が規則に合うなら true。すべて有限の値で、位置は ±kMaxLayerExtent、大きさは 0 より
/// 大きく kMaxLayerExtent 以下、クロップは各辺 0 以上で左右と上下の和が 1 未満、不透明度は 0〜1。
[[nodiscard]] bool is_valid_geometry(const LayerGeometry& geometry) noexcept;

}  // namespace vocroz::video
