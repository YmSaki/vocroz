// SPDX-License-Identifier: AGPL-3.0-only
//
// 番組の映像の録画のファイルの置き場所（docs/adr/0046-video-architecture.md）。
// - 開始: メディアフォルダの下に録音と同じ形のテイクのフォルダ（YYYYMMDD-HHMMSS）を作り、
//   その中の video::kRecordingFileName に書かせる。録音のテイクと同じ規則で名前を決めるので、
//   create_take_folder() を使う
// - 起動時の復旧: pa-video は録画中に目印（.partial）を置き、正常に閉じたら消す。pa-engine は
//   起動時にメディアフォルダの直下のテイクのフォルダから目印を探し、残っていれば異常終了で
//   閉じられなかった録画として pa-video に復旧を求める
// ファイルシステムだけを使うので、Linux でも単体テストする。
#pragma once

#include <chrono>
#include <string>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/session/ports/video_process_control.h"

namespace vocroz::engine {

/// テイクのフォルダを作り、録画のファイルを決める。
/// @param media_folder メディアフォルダ（UTF-8）。なければ作る
/// @param now          テイクのフォルダの名前にする時刻
/// @return テイクの名前と録画のファイルの絶対パス（UTF-8）。フォルダを作れなければ
///         kFolderUnavailable
/// スレッド安全性: コントロールスレッドから呼ぶ（ファイルシステムを変える）。
[[nodiscard]] common::Result<session::VideoRecordingTarget, control_protocol::VideoRecorderResult>
make_video_recording_target(const std::string& media_folder,
                            std::chrono::system_clock::time_point now);

/// 異常終了で閉じられなかった録画のファイルを探す。メディアフォルダの直下のフォルダにある
/// 目印（kRecordingFileName + kRecordingMarkerSuffix）を探し、録画のファイルのパスにして返す。
/// 深いフォルダは探さない（録画はテイクのフォルダにだけ作る。起動を遅らせない）。
/// @param media_folder メディアフォルダ（UTF-8）。なければ空を返す
/// @return 録画のファイルの絶対パス（UTF-8、is_valid_recording_path() を満たすもの）を名前の順に
/// スレッド安全性: どのスレッドからも呼び出し可能（ファイルシステムを読むだけ）。
[[nodiscard]] std::vector<std::string> find_interrupted_recordings(const std::string& media_folder);

}  // namespace vocroz::engine
