// SPDX-License-Identifier: AGPL-3.0-only
//
// 文字列のフィールドの種類ごとの規則。同じ種類のフィールドは、どのメッセージでも同じ規則で検査する。
#pragma once

#include "vocroz/control_protocol/constants.h"

#include "control_protocol_constants.h"
#include "wire/object_reader.h"

namespace vocroz::control_protocol::wire {

/// request_id、entity_id、participant_id。
inline constexpr TextRule kIdentifierRule{1, kMaxIdentifierBytes, Charset::kIdentifier};

/// メッセージの種別（type）。
inline constexpr TextRule kTypeRule{1, kMaxIdentifierBytes, Charset::kLowerSnake};

/// 招待コードか招待 URL。形式の検証は session が行う。
inline constexpr TextRule kInviteRule{1, kMaxInviteBytes, Charset::kAny};

/// 招待 URL（表示用）。
inline constexpr TextRule kUrlRule{1, kMaxUrlBytes, Charset::kAny};

/// 入力デバイスの永続 ID。
inline constexpr TextRule kDeviceIdRule{1, kMaxDeviceIdBytes, Charset::kAny};
inline constexpr TextRule kMidiDeviceIdRule{1, kMaxMidiDeviceIdBytes, Charset::kAny};

/// プラグインの識別子（JUCE の PluginDescription::createIdentifierString()）。名前を含むので
/// 文字の種類は制限しない。
inline constexpr TextRule kPluginIdRule{1, kMaxPluginIdBytes, Charset::kAny};

/// 表示用の文字列（名前、短い識別 ID、バージョン）。IDLE のセッション名のように空のこともある。
inline constexpr TextRule kTextRule{0, kMaxTextBytes, Charset::kAny};

/// 通知の種別と、埋め込む値の名前。UI の文字列リソースのキーと埋め込み位置の名前になる。
inline constexpr TextRule kNoticeKeyRule{1, kMaxNoticeKeyBytes, Charset::kLowerSnake};

/// 通知に埋め込む値。
inline constexpr TextRule kNoticeValueRule{0, kMaxNoticeValueBytes, Charset::kAny};

/// SRTP 外部出力の宛先のホスト名か IP アドレス。未設定は空。形式の検証は名前解決で行う。
inline constexpr TextRule kHostRule{0, kMaxExternalOutputHostBytes, Charset::kAny};
/// SRTP 外部出力の鍵。形式の検証は session が行う（transport の parse_srtp_master_key()）。
inline constexpr TextRule kSrtpKeyRule{1, kMaxSrtpKeyBytes, Charset::kAny};

/// 映像の外部出力の宛先のホスト名か IP アドレス。未設定は空。制御文字は session が確かめる。
inline constexpr TextRule kVideoOutputHostRule{0, kMaxVideoOutputHostBytes, Charset::kAny};
/// 映像の外部出力の SRT の stream ID。空は送らない。制御文字は session が確かめる。
inline constexpr TextRule kStreamIdRule{0, kMaxVideoOutputStreamIdBytes, Charset::kAny};
/// 映像の外部出力の SRT の passphrase。制御文字は session が確かめる。
inline constexpr TextRule kPassphraseRule{kMinVideoOutputPassphraseBytes,
                                          kMaxVideoOutputPassphraseBytes, Charset::kAny};

/// メディアフォルダのパス。存在するかの確かめはエンジンが行う。未設定は空。
inline constexpr TextRule kMediaFolderRule{0, kMaxMediaFolderBytes, Charset::kAny};
/// メディアのライブラリの相対パス。ライブラリにあるかはエンジンが確かめる。空はファイルを外す。
inline constexpr TextRule kMediaPathRule{0, kMaxMediaPathBytes, Charset::kAny};
/// 録音のトラックのファイル名。
inline constexpr TextRule kFileNameRule{1, kMaxFileNameBytes, Charset::kAny};
/// 映像のプレビューの JPEG（Base64）。中身の検証（JPEG として読めるか）は UI の描画で行う。
inline constexpr TextRule kPreviewJpegRule{4, kMaxPreviewBase64Bytes, Charset::kBase64};
}  // namespace vocroz::control_protocol::wire
