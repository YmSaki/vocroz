// SPDX-License-Identifier: AGPL-3.0-only
//
// VOCROZ の録画ファイル（fragmented MP4）から、計測に使う時刻を読みます。
// 映像と音声の中身（H.264 と AAC）は外部のツール（ffmpeg）で Y4M と WAV に変換してから読みます
// （docs/adr/0046-video-architecture.md。復号の部品を試験ツールに持たないため）。変換すると
// フレームごとの時刻が失われるので、録画ファイルからフレームの表示時刻と音声の始まりを読み、
// Y4M の n 番目のフレームと WAV の先頭に当てはめます。
#pragma once

#include <filesystem>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/video/fmp4_reader.h"

namespace vocroz::tools {
/// 録画ファイルの時刻。
struct Mp4MediaTimes {
    /// 映像のフレームごとの表示時刻（ミリ秒、録画の始まりが 0）。デコードの順と同じ
    std::vector<double> video_frame_ms;
    /// 音声の最初のサンプルの表示時刻（ミリ秒）。先頭の遅れ（priming）は編集リストで
    /// 飛ばされるので、0 より前にはなりません
    double audio_start_ms = 0.0;
};

/// 時刻を読めない理由。
enum class Mp4TimelineError {
    /// ファイルを読めないか、fragmented MP4 として読めない
    kUnreadable,
    /// 映像か音声のトラックがない、またはサンプルがない
    kMissingTrack,
};

/// 読み取ったトラックの情報から時刻を求めます。
[[nodiscard]] common::Result<Mp4MediaTimes, Mp4TimelineError> media_times_of(
    const video::Fmp4Timeline& timeline);

/// 録画ファイルを読み、時刻を返します。
[[nodiscard]] common::Result<Mp4MediaTimes, Mp4TimelineError> read_mp4_media_times(
    const std::filesystem::path& path);
}  // namespace vocroz::tools
