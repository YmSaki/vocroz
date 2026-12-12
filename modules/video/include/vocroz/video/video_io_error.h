// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の入出力のポート（ports/）が返す失敗の理由。
#pragma once

namespace vocroz::video {

/// 映像の入出力の失敗。
enum class VideoIoError {
    kUnsupported,  ///< この PC では使えない（OS が古い、H.264 のエンコーダーがない）
    kDeviceLost,   ///< GPU のデバイスが失われた。部品を作り直す
    kBufferFull,   ///< 送信のバッファがいっぱい（待たずに捨てる）
    kWriteFailed,  ///< ファイルを開けない、書けない、読めない
    /// ディスクの空きが下限（録音と同じ kMinFreeDiskBytes）を下回った。音声を止めないよう、
    /// 録画だけを止める（docs/adr/0043-recording-and-media-player.md と同じ規則）
    kDiskFull,
    kConnectionFailed,  ///< 外部出力の接続が切れたか、確立できない
    kEncodeFailed,      ///< エンコードかプレビューの作成に失敗した
    /// 取り込む対象が見つからないか読めない（ウィンドウやモニターがない、静止画のファイルがないか、
    /// 形式か大きさが対応外か、壊れている）。ドメインはそのソースを LOST にする
    kSourceUnavailable,
};

}  // namespace vocroz::video
