// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画のファイルの名前と置き場所の約束（docs/adr/0046-video-architecture.md）。
// 置き場所は録音（docs/adr/0043-recording-and-media-player.md）にそろえ、メディアフォルダの下の
// 開始ごとのテイクのフォルダ（YYYYMMDD-HHMMSS）に kRecordingFileName で書く。
// 録画中は隣に目印（kRecordingMarkerSuffix）を置き、正常に閉じたら消す。pa-engine は起動時に
// 目印を探し、残っていれば pa-video に復旧を頼む。
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "vocroz/video/constants.h"

namespace vocroz::video {

/// テイクのフォルダの中の、番組の映像の録画のファイル名。録音のトラックと並べたときに先頭に
/// 来るよう、録音のファイル名と同じく番号を前に付ける。
inline constexpr std::string_view kRecordingFileName = "01-Program.mp4";

/// 録画のファイルの拡張子。
inline constexpr std::string_view kRecordingExtension = ".mp4";

/// 録画中の目印のファイル名の接尾辞（"01-Program.mp4.partial"）。
inline constexpr std::string_view kRecordingMarkerSuffix = ".partial";

/// 録画のファイルのパスの上限（バイト、UTF-8）。メディアフォルダの上限に、テイクのフォルダ名
/// （"YYYYMMDD-HHMMSS-NN"）とファイル名と区切りの分を足す。
inline constexpr std::size_t kMaxRecordingPathBytes = kMaxVideoMediaFolderBytes + 64;

/// 録画のファイルのパスとして受け付けられるか。空でなく、上限の内で、NUL を含まず、
/// kRecordingExtension で終わる。pa-engine と pa-video の間のメッセージで受け取ったパスを、
/// ファイルを作る前に確かめる。
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] bool is_valid_recording_path(std::string_view path) noexcept;

/// 録画のファイルの目印のパス。
/// @param recording_path 録画のファイルのパス
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] std::string recording_marker_path(std::string_view recording_path);

/// 目印のパスから、録画のファイルのパスを求める。
/// @param marker_path 目印のファイルのパス
/// @return 録画のファイルのパス。目印の名前の形でなければ空
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] std::string recording_path_of_marker(std::string_view marker_path);

}  // namespace vocroz::video
