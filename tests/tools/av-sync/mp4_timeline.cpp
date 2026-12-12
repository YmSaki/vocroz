// SPDX-License-Identifier: AGPL-3.0-only
//
// 録画ファイルから計測に使う時刻を読みます。
#include "mp4_timeline.h"

#include <algorithm>
#include <fstream>

namespace vocroz::tools {
namespace {
// 時刻の単位を秒からミリ秒に換算します。
constexpr double kMillisecondsPerSecond = 1000.0;

double presentation_ms(const video::Fmp4TrackTimeline& track, std::uint64_t decode_time) {
    const double media = static_cast<double>(decode_time) - static_cast<double>(track.media_start);
    return media * kMillisecondsPerSecond / track.timescale;
}
}  // namespace

common::Result<Mp4MediaTimes, Mp4TimelineError> media_times_of(
    const video::Fmp4Timeline& timeline) {
    const auto* video = timeline.find(video::kFmp4VideoHandler);
    const auto* audio = timeline.find(video::kFmp4SoundHandler);
    if (!video || !audio || video->samples.empty() || audio->samples.empty())
        return common::make_unexpected(Mp4TimelineError::kMissingTrack);
    Mp4MediaTimes times;
    times.video_frame_ms.reserve(video->samples.size());
    for (const auto& sample : video->samples)
        times.video_frame_ms.push_back(presentation_ms(*video, sample.decode_time));
    // 編集リストより前のサンプル（先頭の遅れ）は再生されないので、WAV の先頭は 0 より前にならない。
    times.audio_start_ms =
        std::max(0.0, presentation_ms(*audio, audio->samples.front().decode_time));
    return times;
}

common::Result<Mp4MediaTimes, Mp4TimelineError> read_mp4_media_times(
    const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (!file || ec)
        return common::make_unexpected(Mp4TimelineError::kUnreadable);
    const video::Fmp4ReadAt read_at = [&file](std::uint64_t offset, std::span<std::uint8_t> out) {
        file.clear();
        file.seekg(static_cast<std::streamoff>(offset));
        file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
        return static_cast<std::size_t>(file.gcount()) == out.size();
    };
    const auto timeline = video::read_fmp4_timeline(size, read_at);
    if (!timeline)
        return common::make_unexpected(Mp4TimelineError::kUnreadable);
    return media_times_of(timeline.value());
}
}  // namespace vocroz::tools
