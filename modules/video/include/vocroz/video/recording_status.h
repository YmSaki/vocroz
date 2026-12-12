// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画の結果の値（docs/adr/0046-video-architecture.md の「コンテナと異常終了からの復旧」）。
// pa-video が pa-engine へ知らせ、session が UI へ伝える。
#pragma once

namespace vocroz::video {

/// 録画が止まった理由（録画を続けられなかったとき）。どれも音声の処理は止めない。
enum class RecordingFailure {
    kDiskFull,     ///< ディスクの空きが下限を下回った
    kWriteFailed,  ///< ファイルを作れない、書けない
    kWriteStalled,  ///< 書き出しが 4 秒分より遅れた（ディスクが追い付かない）
    kEncoderUnavailable,  ///< H.264 か AAC のエンコーダーがこの PC にない
    kEncodeFailed,  ///< エンコードに失敗した（音声の時間軸が大きく飛んだときを含む）
    kDeviceLost,  ///< GPU のデバイスが失われた（そこまでのファイルは再生できる）
};

/// 録画の状態の知らせ。
enum class RecordingEvent {
    kStarted,  ///< ファイルを作り、書き始めた
    kStopped,  ///< 求めに応じて止め、ファイルを閉じた
    kFailed,   ///< 続けられずに止め、そこまでを閉じた
};

/// 異常終了した録画の復旧の結果。
enum class RecoveryOutcome {
    kComplete,  ///< 切り詰める部分がなかった（閉じ終わる直前に落ちたなど）
    kTruncated,  ///< 最後の完全なフラグメントの後ろを切り詰めた
    kUnreadable,  ///< 頭（ftyp と moov）が書けていない。ファイルには触れずに残す
    kFailed,  ///< ファイルを開けない、読めない、切り詰められない
};

}  // namespace vocroz::video
