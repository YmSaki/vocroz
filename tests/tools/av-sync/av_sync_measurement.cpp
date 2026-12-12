// SPDX-License-Identifier: AGPL-3.0-only
//
// 試験ファイルから光とクリックの時間差を求めます。
#include "av_sync_measurement.h"

#include <limits>
#include <utility>

#include "wav_file.h"
#include "y4m_file.h"

namespace vocroz::tools {
namespace {
constexpr double kMsPerSecond = 1000.0;

// 区間の端を、映像の始まりからのミリ秒にします。負の値は最後のフレームの時刻から数えます。
double window_edge_ms(int seconds, double last_frame_ms) {
    const double ms = seconds * kMsPerSecond;
    return seconds < 0 ? last_frame_ms + ms : ms;
}

// 区間の外の組を除きます。
void keep_window(AvSyncReport& report, const AvSyncWindow& window, double last_frame_ms) {
    const double from = window.from_s ? window_edge_ms(*window.from_s, last_frame_ms)
                                      : -std::numeric_limits<double>::infinity();
    const double to = window.to_s ? window_edge_ms(*window.to_s, last_frame_ms)
                                  : std::numeric_limits<double>::infinity();
    AvSyncReport kept;
    kept.unmatched_video = report.unmatched_video;
    kept.unmatched_audio = report.unmatched_audio;
    for (std::size_t i = 0; i < report.offsets_ms.size(); ++i) {
        if (report.video_ms[i] >= from && report.video_ms[i] < to) {
            kept.offsets_ms.push_back(report.offsets_ms[i]);
            kept.video_ms.push_back(report.video_ms[i]);
        }
    }
    report = std::move(kept);
}
}  // namespace

common::Result<AvSyncMeasurement, AvSyncMeasurementError> measure_files(
    const std::filesystem::path& video_path, const std::filesystem::path& audio_path,
    const AvSyncDetectorSettings& settings, const Mp4MediaTimes* times,
    const AvSyncWindow& window) {
    auto video = read_y4m(video_path);
    if (!video)
        return common::make_unexpected(AvSyncMeasurementError::kVideoFile);
    auto audio = read_wav(audio_path);
    if (!audio)
        return common::make_unexpected(AvSyncMeasurementError::kAudioFile);
    if (times && times->video_frame_ms.size() != video.value().frame_lumas.size())
        return common::make_unexpected(AvSyncMeasurementError::kFrameCountMismatch);
    const auto flashes =
        times
            ? detect_video_onsets_at_ms(video.value().frame_lumas, times->video_frame_ms, settings)
            : detect_video_onsets_ms(video.value().frame_lumas, video.value().fps, settings);
    auto clicks =
        detect_audio_onsets_ms(audio.value().samples, audio.value().sample_rate, settings);
    if (times) {
        for (double& t : clicks)
            t += times->audio_start_ms;
    }
    auto report = pair_onsets(flashes, clicks, settings);
    const auto& lumas = video.value().frame_lumas;
    if (!lumas.empty() && (window.from_s || window.to_s)) {
        const double last_frame_ms =
            times ? times->video_frame_ms.back()
                  : static_cast<double>(lumas.size() - 1) * kMsPerSecond / video.value().fps;
        keep_window(report, window, last_frame_ms);
    }
    auto stats = summarize(report.offsets_ms);
    return AvSyncMeasurement{std::move(report), stats};
}
}  // namespace vocroz::tools
