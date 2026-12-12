// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-engine と pa-video の間のメッセージの JSON のエンコードとデコード（信頼境界）。
// 実装は src/wire/link_message_codec.cpp にあり、JSON の形はそこ 1 か所で決める。
// 相手のプロセスから受け取った文字列は、デコードで検証してから使う（AGENTS.md 6.3）。
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

#include "vocroz/common/result.h"
#include "vocroz/video/link_messages.h"

namespace vocroz::video {

/// デコードの失敗の原因。
enum class LinkDecodeError {
    kTooLarge,      ///< kMaxLinkMessageBytes を超えている
    kMalformed,     ///< JSON のオブジェクトとして読めない
    kUnknownType,   ///< type がないか、未知の種別
    kInvalidField,  ///< 必須のフィールドがない、型や範囲が違う、定義されていないフィールドがある
};

/// JPEG のバイト列からプレビューのメッセージを作る（Base64 にする）。
/// @param jpeg JPEG のバイト列。kMaxPreviewJpegBytes 以下であること（超えるとデコード側で拒まれる）
/// スレッド安全性: 状態を持たないので、どのスレッドからも同時に呼び出し可能。
[[nodiscard]] VideoPreviewFrame make_preview_frame(std::span<const std::uint8_t> jpeg);

/// pa-video から pa-engine へのメッセージを JSON にする。
/// スレッド安全性: 状態を持たないので、どのスレッドからも同時に呼び出し可能。
[[nodiscard]] std::string encode_video_to_engine(const VideoToEngineMessage& message);

/// pa-video から受け取った JSON を検証してメッセージにする（pa-engine 側）。
/// @param text 受け取った 1 メッセージの JSON（未検証）
/// @return メッセージか、失敗の原因
/// スレッド安全性: 状態を持たないので、どのスレッドからも同時に呼び出し可能。
[[nodiscard]] common::Result<VideoToEngineMessage, LinkDecodeError> decode_video_to_engine(
    std::string_view text);

/// pa-engine から pa-video へのメッセージを JSON にする。
/// スレッド安全性: 状態を持たないので、どのスレッドからも同時に呼び出し可能。
[[nodiscard]] std::string encode_engine_to_video(const EngineToVideoMessage& message);

/// pa-engine から受け取った JSON を検証してメッセージにする（pa-video 側）。
/// @param text 受け取った 1 メッセージの JSON（未検証）
/// @return メッセージか、失敗の原因
/// スレッド安全性: 状態を持たないので、どのスレッドからも同時に呼び出し可能。
[[nodiscard]] common::Result<EngineToVideoMessage, LinkDecodeError> decode_engine_to_video(
    std::string_view text);

}  // namespace vocroz::video
