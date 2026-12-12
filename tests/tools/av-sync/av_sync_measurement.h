// SPDX-License-Identifier: AGPL-3.0-only
//
// 計測の誤り。
#pragma once

#include <filesystem>
#include <optional>

#include "vocroz/common/result.h"

#include "av_sync_detector.h"
#include "mp4_timeline.h"

namespace vocroz::tools {
/// 計測の誤り。
enum class AvSyncMeasurementError {
    /// 映像ファイルを読めない
    kVideoFile,
    /// 音声ファイルを読めない
    kAudioFile,
    /// 録画ファイルのフレームの数が映像ファイルと合わない（変換でフレームが増減した）
    kFrameCountMismatch,
};

/// 計測の結果（組ごとのずれと、その統計）。
/// 統計に入れる区間。光の時刻が [from_s, to_s) の組だけを数えます。負の値は映像の最後の
/// フレームの時刻から数えます（-60 なら最後の 1 分の始まり）。長時間の録画の最初と最後の
/// ずれを比べるために使います。対応しなかった光と音の数は区間に関係なくファイル全体の数です。
struct AvSyncWindow {
    std::optional<int> from_s;
    std::optional<int> to_s;
};

struct AvSyncMeasurement {
    AvSyncReport report;
    AvSyncStats stats;
};

/// 映像と音声の順でファイルを読み、対応と統計を返します。
/// times を渡すと、映像の n 番目のフレームの時刻と音声の先頭の時刻を録画ファイルの時刻にします
/// （渡さなければ、映像は一定のフレームレート、音声は 0 から始まるとみなします）。
[[nodiscard]] common::Result<AvSyncMeasurement, AvSyncMeasurementError> measure_files(
    const std::filesystem::path& video_path, const std::filesystem::path& audio_path,
    const AvSyncDetectorSettings& settings, const Mp4MediaTimes* times = nullptr,
    const AvSyncWindow& window = {});
}  // namespace vocroz::tools
