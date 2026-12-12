// SPDX-License-Identifier: AGPL-3.0-only
//
// control-protocol の中だけで使う、文字列のフィールドの長さの上限。
// どれも想定される値より十分大きくし、異常に長い値だけを拒否する。
#pragma once

#include <cstddef>

#include "vocroz/control_protocol/constants.h"

namespace vocroz::control_protocol {

/// request_id、entity_id、participant_id の最大バイト数。UI とエンジンが振る短い ID なので 64
/// で足りる。
inline constexpr std::size_t kMaxIdentifierBytes = 64;

/// 招待 URL（invite_url）の最大バイト数。kMaxInviteBytes と同じ値の URL を表示するため。
inline constexpr std::size_t kMaxUrlBytes = kMaxInviteBytes;

/// 入力デバイスの永続 ID の最大バイト数。WASAPI のエンドポイント ID は 60 字前後で、余裕を見る。
inline constexpr std::size_t kMaxDeviceIdBytes = 512;

// プラグインの識別子と表示用の文字列の上限（kMaxPluginIdBytes、kMaxTextBytes）は、session が
// プラグインの一覧を送る前に確かめるので、公開ヘッダー（constants.h）に置いている。

/// 通知の種別（notice の code）と、埋め込む値の名前の最大バイト数。
inline constexpr std::size_t kMaxNoticeKeyBytes = 64;

/// 通知に埋め込む値の最大バイト数。
inline constexpr std::size_t kMaxNoticeValueBytes = 1024;

/// 録音のトラックのファイル名の最大バイト数（番号、表示名 80 バイト、拡張子が収まる長さ）。
inline constexpr std::size_t kMaxFileNameBytes = 128;

/// 映像のプレビューの JPEG（Base64）の最大バイト数。pa-video が作る JPEG の上限（40 KiB。
/// video の kMaxPreviewJpegBytes。control-protocol は video に依存しないので値を写す）を Base64 に
/// した長さ。イベント全体が kMaxMessageBytes に収まる。
inline constexpr std::size_t kMaxPreviewBase64Bytes = (std::size_t{40} * 1024 + 2) / 3 * 4;

}  // namespace vocroz::control_protocol
