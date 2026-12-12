// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のソース（静止画、ウィンドウ、画面）の値型。
// 取り込む対象は、次の起動でも同じものを探せる識別子で持つ（docs/adr/0046-video-architecture.md）。
// ウィンドウは実行ファイル名とタイトル、画面はモニターのデバイス名、静止画はメディアフォルダからの
// 相対パス。ウィンドウのハンドルのような、起動ごとに変わる値は持たない。
#pragma once

#include <string>

namespace vocroz::video {

/// ソースの種類。
enum class VideoSourceKind {
    kStillImage,  ///< 静止画（PNG、JPEG、BMP、GIF の最初のフレーム）
    kWindow,      ///< ウィンドウのキャプチャ
    kDisplay,     ///< 画面（モニター）のキャプチャ
};

/// 映像のソース 1 つ。種類に関係のない識別子の欄は空にする。
struct VideoSource {
    /// UI が振る ID（"src-" で始まる）。
    std::string id;
    /// 表示名。
    std::string name;
    VideoSourceKind kind = VideoSourceKind::kStillImage;
    /// 静止画: メディアフォルダからの相対パス（区切りは "/"）。
    std::string still_image_path;
    /// ウィンドウ: 実行ファイル名（例: "obs64.exe"）。
    std::string window_executable;
    /// ウィンドウ: タイトル。
    std::string window_title;
    /// 画面: モニターのデバイス名（例: "\\.\DISPLAY1"）。
    std::string display_device;
    /// ウィンドウと画面: マウスカーソルを含める。
    bool capture_cursor = false;

    friend bool operator==(const VideoSource&, const VideoSource&) = default;
};

}  // namespace vocroz::video
