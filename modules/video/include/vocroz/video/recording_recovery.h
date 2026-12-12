// SPDX-License-Identifier: AGPL-3.0-only
//
// 異常終了で書きかけのまま残った録画のファイルの復旧（docs/adr/0046-video-architecture.md の
// 「コンテナと異常終了からの復旧」）。
// ファイルを先頭から読み、最後の完全なフラグメントの後ろ（書きかけの moof や mdat）を
// 切り詰める。どのフラグメントも IDR から始まり、moof と mdat の組で完結しているので、
// 切り詰めたファイルはそこまでを再生できる。頭（ftyp と moov）が書けていないファイルは、
// 利用者のデータを消さないよう、触れずに残す。
#pragma once

#include "vocroz/video/ports/recording_file.h"
#include "vocroz/video/recording_status.h"

namespace vocroz::video {

/// 録画のファイルを、最後の完全なフラグメントまでに切り詰めて閉じる。
/// @param file 開き直した録画のファイル（RecordingStorage::open()）
/// @return 結果。読めないか切り詰められなければ kFailed、頭が書けていなければ kUnreadable
/// スレッド安全性: pa-video の録画の書き出しスレッドから呼ぶ（ファイルの読み書きでブロックする）。
[[nodiscard]] RecoveryOutcome truncate_to_last_fragment(RecordingFile& file);

}  // namespace vocroz::video
