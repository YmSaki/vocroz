// SPDX-License-Identifier: AGPL-3.0-only
//
// recording_muxer.h の実装。

#include "vocroz/video/recording_muxer.h"

#include <utility>

#include "detail/h264_nal_utils.h"
#include "wire/fmp4_writer.h"

namespace vocroz::video {

RecordingMuxer::RecordingMuxer(RecordingMuxerSettings settings) : settings_(settings) {}

RecordingMuxer::~RecordingMuxer() = default;

common::Result<std::optional<RecordingChunk>, RecordingMuxError> RecordingMuxer::add_video(
    const EncodedVideoFrame& frame) {
    if (finished_) {
        return std::optional<RecordingChunk>{};
    }
    if (!writer_) {
        // ファイルの頭には SPS と PPS が要るので、それを含む IDR フレームから始める。
        const auto parameter_sets = frame.idr ? detail::find_parameter_sets(frame.data)
                                              : std::optional<detail::ParameterSets>{};
        auto sample = detail::annexb_to_sample(frame.data);
        if (!parameter_sets || sample.empty()) {
            ++stats_.dropped_video;
            return std::optional<RecordingChunk>{};
        }
        writer_ = std::make_unique<wire::Fmp4Writer>(
            wire::Fmp4VideoTrack{settings_.size, *parameter_sets, settings_.video_bitrate},
            wire::Fmp4AudioTrack{settings_.audio_bitrate, settings_.audio_priming});
        start_ = frame.timestamp;
        last_video_timestamp_ = frame.timestamp;
        video_.push_back(PendingVideo{std::move(sample), frame.timestamp, true});
        drop_stale_audio();
        return std::optional<RecordingChunk>{RecordingChunk{writer_->init_segment(), 0}};
    }
    if (frame.timestamp <= *last_video_timestamp_) {
        ++stats_.dropped_video;
        return std::optional<RecordingChunk>{};
    }
    auto sample = detail::annexb_to_sample(frame.data);
    if (sample.empty()) {
        ++stats_.dropped_video;
        return std::optional<RecordingChunk>{};
    }
    last_video_timestamp_ = frame.timestamp;
    std::optional<RecordingChunk> chunk;
    if (frame.idr) {
        chunk = flush(frame.timestamp);
    } else if (frame.timestamp - video_.front().timestamp > kMaxFragmentSeconds * kVideoTimescale) {
        return common::make_unexpected(RecordingMuxError::kFragmentTooLong);
    }
    video_.push_back(PendingVideo{std::move(sample), frame.timestamp, frame.idr});
    return chunk;
}

void RecordingMuxer::add_audio(const EncodedAudioFrame& frame) {
    if (finished_ || frame.duration == 0 || frame.data.empty()) {
        ++stats_.dropped_audio;
        return;
    }
    audio_.push_back(PendingAudio{frame.data, frame.timestamp, frame.duration});
    pending_audio_duration_ += frame.duration;
    // 映像が来ない（合成かエンコードが止まっている）間に溜めすぎない。
    while (pending_audio_duration_ > kMaxPendingAudioSeconds * kVideoTimescale) {
        pending_audio_duration_ -= audio_.front().duration;
        audio_.pop_front();
        ++stats_.dropped_audio;
    }
    if (start_) {
        drop_stale_audio();
    }
}

std::optional<RecordingChunk> RecordingMuxer::finish() {
    if (finished_ || !writer_) {
        finished_ = true;
        return std::nullopt;
    }
    RecordingChunk chunk = flush(std::nullopt);
    auto index = writer_->finish();
    chunk.bytes.insert(chunk.bytes.end(), index.begin(), index.end());
    finished_ = true;
    return chunk;
}

void RecordingMuxer::drop_stale_audio() {
    // 音声のメディアの時刻は、録画の始まりを 0 とし、先頭の遅れの分だけ後ろへずらす。
    // 0 より前（録画の始まりより前）と、もう書いた音声に重なるフレームは書けない。
    const std::int64_t floor = audio_end_.value_or(0);
    while (!audio_.empty() &&
           audio_.front().timestamp - *start_ + settings_.audio_priming < floor) {
        pending_audio_duration_ -= audio_.front().duration;
        audio_.pop_front();
        ++stats_.dropped_audio;
    }
}

RecordingChunk RecordingMuxer::flush(std::optional<std::int64_t> end) {
    const std::int64_t start = *start_;
    const std::int64_t video_end =
        end.value_or(video_.back().timestamp + kVideoTimescale / settings_.fps);

    std::vector<wire::Fmp4Sample> video_samples;
    video_samples.reserve(video_.size());
    for (std::size_t i = 0; i < video_.size(); ++i) {
        const std::int64_t next = i + 1 < video_.size() ? video_[i + 1].timestamp : video_end;
        video_samples.push_back(wire::Fmp4Sample{
            video_[i].sample, static_cast<std::uint32_t>(next - video_[i].timestamp),
            video_[i].idr});
    }
    const wire::Fmp4Run video_run{static_cast<std::uint64_t>(video_.front().timestamp - start),
                                  video_samples};

    // 音声は、映像の終わりより前に始まるフレームを、途切れずに続く限り入れる。最後の
    // フラグメントでは残りをすべて入れる。途切れた後ろは次のフラグメントで、新しい時刻から書く。
    drop_stale_audio();
    const std::int64_t priming = settings_.audio_priming;
    std::vector<wire::Fmp4Sample> audio_samples;
    std::size_t audio_count = 0;
    std::optional<std::int64_t> audio_base;
    std::int64_t audio_cursor = 0;
    for (const auto& frame : audio_) {
        const std::int64_t media_time = frame.timestamp - start + priming;
        if (end && frame.timestamp >= *end) {
            break;
        }
        if (audio_base && media_time != audio_cursor) {
            break;
        }
        if (!audio_base) {
            audio_base = media_time;
        }
        audio_cursor = media_time + frame.duration;
        audio_samples.push_back(wire::Fmp4Sample{frame.data, frame.duration, true});
        ++audio_count;
    }
    const wire::Fmp4Run audio_run{static_cast<std::uint64_t>(audio_base.value_or(0)),
                                  audio_samples};

    RecordingChunk chunk{writer_->fragment(video_run, audio_run),
                         video_end - video_.front().timestamp};
    stats_.video_samples += video_.size();
    stats_.audio_samples += audio_count;
    ++stats_.fragments;
    video_.clear();
    for (std::size_t i = 0; i < audio_count; ++i) {
        pending_audio_duration_ -= audio_.front().duration;
        audio_.pop_front();
    }
    if (audio_base) {
        audio_end_ = audio_cursor;
    }
    return chunk;
}

RecordingAudioPlan plan_recording_audio(std::uint64_t expected, std::uint64_t first_sample,
                                        std::size_t frames) noexcept {
    RecordingAudioPlan plan;
    if (first_sample >= expected) {
        const std::uint64_t gap = first_sample - expected;
        if (gap > kMaxRecordingSilenceFrames) {
            plan.broken = true;
            return plan;
        }
        plan.silence_frames = gap;
        plan.take_frames = frames;
        return plan;
    }
    const std::uint64_t behind = expected - first_sample;
    plan.skip_frames = behind >= frames ? frames : static_cast<std::size_t>(behind);
    plan.take_frames = frames - plan.skip_frames;
    return plan;
}

}  // namespace vocroz::video
