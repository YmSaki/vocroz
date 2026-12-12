// SPDX-License-Identifier: AGPL-3.0-only
//
// video_recorder.h の実装。

#include "vocroz/video/video_recorder.h"

#include <algorithm>
#include <type_traits>
#include <utility>

#include "vocroz/video/constants.h"
#include "vocroz/video/frame_drop_policy.h"
#include "vocroz/video/recording_recovery.h"

namespace vocroz::video {
namespace {

// 最初のフレームの位置（録画の始まり）が決まるまで取っておく音声のブロックの数。合成した
// フレームの時刻より少し前に読んだブロックが、録画の始まりの位置を含むことがあるため、
// エンコードスレッドの数周期分を持つ。
constexpr std::size_t kHeldAudioBlocks = 8;

// 映像のビットレート（docs/adr/0046-video-architecture.md の「エンコーダー」）。
constexpr std::uint32_t kBitrate1080p60 = 12'000'000;
constexpr std::uint32_t kBitrate1080p30 = 8'000'000;
constexpr std::uint32_t kBitrate720p60 = 6'000'000;
constexpr std::uint32_t kBitrate720p30 = 4'000'000;
constexpr std::uint32_t kHeight1080 = 1080;
constexpr std::uint32_t kFps30 = 30;

RecordingFailure failure_of(VideoIoError error) noexcept {
    switch (error) {
        case VideoIoError::kUnsupported:
            return RecordingFailure::kEncoderUnavailable;
        case VideoIoError::kDeviceLost:
            return RecordingFailure::kDeviceLost;
        case VideoIoError::kDiskFull:
            return RecordingFailure::kDiskFull;
        case VideoIoError::kWriteFailed:
            return RecordingFailure::kWriteFailed;
        case VideoIoError::kBufferFull:
        case VideoIoError::kConnectionFailed:
        case VideoIoError::kEncodeFailed:
        case VideoIoError::kSourceUnavailable:
            return RecordingFailure::kEncodeFailed;
    }
    return RecordingFailure::kEncodeFailed;
}

StreamFailure stream_failure_of(VideoIoError error) noexcept {
    switch (error) {
        case VideoIoError::kUnsupported:
            return StreamFailure::kEncoderUnavailable;
        case VideoIoError::kDeviceLost:
            return StreamFailure::kDeviceLost;
        case VideoIoError::kBufferFull:
        case VideoIoError::kWriteFailed:
        case VideoIoError::kDiskFull:
        case VideoIoError::kConnectionFailed:
        case VideoIoError::kEncodeFailed:
        case VideoIoError::kSourceUnavailable:
            return StreamFailure::kEncodeFailed;
    }
    return StreamFailure::kEncodeFailed;
}

}  // namespace

std::uint32_t recording_video_bitrate(const VideoCanvas& canvas) noexcept {
    const bool full_hd = canvas.height >= kHeight1080;
    const bool high_rate = canvas.fps > kFps30;
    if (full_hd) {
        return high_rate ? kBitrate1080p60 : kBitrate1080p30;
    }
    return high_rate ? kBitrate720p60 : kBitrate720p30;
}

/// 録画と外部出力で共有するエンコーダーの、エンコードスレッドの状態。
struct VideoRecorder::Encoders {
    struct HeldBlock {
        std::uint64_t first_sample = 0;
        std::vector<float> left;
        std::vector<float> right;
    };

    VideoCanvas canvas;
    std::unique_ptr<VideoEncoder> video;
    std::unique_ptr<AudioEncoder> audio;
    /// 最初のフレームのタイムスタンプ。音声はこの位置から渡す。
    std::optional<std::int64_t> start_position;
    /// 次にエンコーダーに渡す音声のサンプル位置。
    std::uint64_t next_audio = 0;
    /// 次に IDR を求めるタイムスタンプ。
    std::int64_t next_idr = 0;
    /// 最初のフレームの位置が決まる前に読んだ音声のブロック。
    std::deque<HeldBlock> held;
};

/// 録画 1 回分の、エンコードスレッドの状態。
struct VideoRecorder::Session {
    Session(std::uint64_t id_, std::string path_, const RecordingMuxerSettings& settings,
            std::int64_t started_qpc_)
        : id(id_), path(std::move(path_)), muxer(settings), started_qpc(started_qpc_) {}

    std::uint64_t id;
    std::string path;
    RecordingMuxer muxer;
    std::int64_t started_qpc;
};

VideoRecorder::VideoRecorder(Ports ports, std::int64_t qpc_frequency)
    : ports_(ports),
      qpc_frequency_(qpc_frequency),
      mapper_(qpc_frequency),
      left_(kAudioFeedFramesPerSlot),
      right_(kAudioFeedFramesPerSlot),
      interleaved_(kAudioFeedFramesPerSlot * kAudioFeedChannels) {}

VideoRecorder::~VideoRecorder() = default;

void VideoRecorder::start(const std::string& path, const VideoCanvas& canvas) {
    const std::lock_guard lock(command_mutex_);
    start_command_ = StartCommand{path, canvas};
}

void VideoRecorder::stop() {
    std::optional<StartCommand> canceled;
    {
        const std::lock_guard lock(command_mutex_);
        // まだ取り込まれていない開始の求めは、取り消すだけにする（何も作らない）。録画中なら、
        // その録画も止める。
        canceled = std::exchange(start_command_, std::nullopt);
        stop_command_ = true;
    }
    if (canceled) {
        // 開始の求めには必ず結果を返す（pa-engine は結果が届くまで録画中として扱うため）。
        report(VideoRecordingReport{canceled->path, RecordingEvent::kStopped, std::nullopt});
    }
}

void VideoRecorder::recover(const std::string& path) {
    post(RecoverJob{path});
}

std::vector<RecorderReport> VideoRecorder::take_reports() {
    const std::lock_guard lock(reports_mutex_);
    return std::exchange(reports_, {});
}

// --- エンコードスレッド ---

void VideoRecorder::encode_step(std::int64_t now_qpc) {
    take_commands(now_qpc);
    update_stream();
    if (const auto anchor = ports_.feed.read_anchor()) {
        mapper_.add(
            ClockPoint{anchor->counter, static_cast<std::int64_t>(anchor->sample_position)});
    }
    if (session_ && failed_session_.load(std::memory_order_acquire) == session_->id) {
        // 書き出しスレッドが書けずに閉じた（知らせも済んでいる）。録画だけをやめる。
        session_.reset();
    }
    if (session_ && !session_->muxer.start_position() &&
        now_qpc - session_->started_qpc > kStartTimeoutSeconds * qpc_frequency_) {
        fail(RecordingFailure::kEncodeFailed);
    }
    // 最初のフレームの位置を先に決めてから、音声を読む。
    if (encoders_) {
        encode_frames();
    }
    read_feed();
    if (session_ && FrameDropPolicy::recording_stalled(backlog_.load(std::memory_order_acquire))) {
        fail(RecordingFailure::kWriteStalled);
    }
    release_idle_encoders();
}

void VideoRecorder::take_commands(std::int64_t now_qpc) {
    std::optional<StartCommand> start;
    bool stop = false;
    {
        const std::lock_guard lock(command_mutex_);
        start = std::exchange(start_command_, std::nullopt);
        stop = std::exchange(stop_command_, false);
    }
    if (stop && session_) {
        finish();
    }
    if (!start) {
        return;
    }
    if (session_) {
        report(VideoRecordingReport{start->path, RecordingEvent::kFailed,
                                    RecordingFailure::kWriteFailed});
        return;
    }
    begin(start->path, start->canvas, now_qpc);
}

void VideoRecorder::begin(const std::string& path, const VideoCanvas& canvas,
                          std::int64_t now_qpc) {
    if (encoders_ && encoders_->canvas != canvas) {
        // 外部出力が別の大きさでエンコードしている（キャンバスを変えた直後）。エンコーダーは
        // 作ったときの大きさでしかエンコードできない。
        report(
            VideoRecordingReport{path, RecordingEvent::kFailed, RecordingFailure::kEncodeFailed});
        return;
    }
    if (encoders_) {
        // 動いているエンコーダーの次のフレームを IDR にし、録画をそこから始める。
        encoders_->video->request_idr();
    } else if (const auto opened = open_encoders(canvas); !opened) {
        report(VideoRecordingReport{path, RecordingEvent::kFailed, failure_of(opened.error())});
        return;
    }
    const RecordingMuxerSettings settings{canvas_size(canvas), canvas.fps,
                                          recording_video_bitrate(canvas), kRecordingAudioBitrate,
                                          encoders_->audio->priming_samples()};
    session_ = std::make_unique<Session>(next_session_++, path, settings, now_qpc);
    post(OpenJob{session_->id, path});
}

common::Result<void, VideoIoError> VideoRecorder::open_encoders(const VideoCanvas& canvas) {
    auto video = ports_.encoders.create_video_encoder(canvas, recording_video_bitrate(canvas));
    if (!video) {
        return common::make_unexpected(video.error());
    }
    auto audio = ports_.encoders.create_audio_encoder(kRecordingAudioBitrate);
    if (!audio) {
        return common::make_unexpected(audio.error());
    }
    encoders_ = std::make_unique<Encoders>();
    encoders_->canvas = canvas;
    encoders_->video = std::move(video).value();
    encoders_->audio = std::move(audio).value();
    // 最初のフレームを IDR にする。
    encoders_->video->request_idr();
    ports_.frames.open();
    return {};
}

void VideoRecorder::update_stream() {
    const auto wanted =
        ports_.streamer != nullptr ? ports_.streamer->media_request() : std::nullopt;
    streaming_ = false;
    if (!wanted) {
        return;
    }
    if (encoders_ && encoders_->canvas != *wanted) {
        // 録画が別の大きさでエンコードしている。外部出力の大きさでは送れない。
        ports_.streamer->fail_media(StreamFailure::kEncodeFailed);
        return;
    }
    if (!encoders_) {
        if (const auto opened = open_encoders(*wanted); !opened) {
            ports_.streamer->fail_media(stream_failure_of(opened.error()));
            return;
        }
    }
    if (ports_.streamer->take_idr_request()) {
        encoders_->video->request_idr();
    }
    streaming_ = true;
}

void VideoRecorder::release_idle_encoders() {
    if (encoders_ && !session_ && !streaming_) {
        // 録画も外部出力もしていない間は、合成したフレームを溜めず、エンコーダーも持たない。
        ports_.frames.close();
        encoders_.reset();
    }
}

void VideoRecorder::fail_encoders(VideoIoError error) {
    fail(error == VideoIoError::kDeviceLost ? RecordingFailure::kDeviceLost
                                            : RecordingFailure::kEncodeFailed);
    if (streaming_) {
        ports_.streamer->fail_media(error == VideoIoError::kDeviceLost
                                        ? StreamFailure::kDeviceLost
                                        : StreamFailure::kEncodeFailed);
        streaming_ = false;
    }
    ports_.frames.close();
    encoders_.reset();
}

void VideoRecorder::deliver_video(const EncodedVideoFrame& frame) {
    if (session_) {
        auto chunk = session_->muxer.add_video(frame);
        if (!chunk) {
            fail(RecordingFailure::kEncodeFailed);
        } else {
            push_chunk(chunk.value());
        }
    }
    if (streaming_) {
        ports_.streamer->push_video(frame);
    }
}

void VideoRecorder::deliver_audio(const EncodedAudioFrame& frame) {
    if (session_) {
        session_->muxer.add_audio(frame);
    }
    if (streaming_) {
        ports_.streamer->push_audio(frame);
    }
}

void VideoRecorder::encode_frames() {
    while (encoders_) {
        auto composed = ports_.frames.pop();
        if (!composed) {
            return;
        }
        const auto timestamp = mapper_.to_sample_position(composed->compose_qpc);
        if (!timestamp) {
            // 音声の時刻との対応がまだない。タイムスタンプを付けられないので捨てる。
            ++stats_.unmapped_frames;
            continue;
        }
        Encoders& e = *encoders_;
        if (!e.start_position) {
            e.start_position = *timestamp;
            e.next_audio = static_cast<std::uint64_t>(*timestamp);
            e.next_idr = *timestamp + kVideoTimescale;
        } else if (*timestamp >= e.next_idr) {
            // 1 秒ごとに IDR を求め、録画のフラグメントを 1 秒にし、外部出力の受信側が途中から
            // 受けても 1 秒以内に復号を始められるようにする。
            e.video->request_idr();
            e.next_idr = *timestamp + kVideoTimescale;
        }
        auto encoded = e.video->encode(composed->frame, *timestamp);
        if (!encoded) {
            fail_encoders(encoded.error());
            return;
        }
        for (const auto& frame : encoded.value()) {
            deliver_video(frame);
        }
    }
}

void VideoRecorder::read_feed() {
    if (encoders_ && encoders_->start_position) {
        // 始まりが決まる前に取っておいたブロックを先に渡す。
        while (encoders_ && !encoders_->held.empty()) {
            const auto block = std::move(encoders_->held.front());
            encoders_->held.pop_front();
            record_block(block.first_sample, block.left, block.right);
        }
    }
    while (const auto block = ports_.feed.read(left_, right_)) {
        ++stats_.audio_blocks;
        if (next_feed_sample_ && block->first_sample != *next_feed_sample_) {
            ++stats_.audio_gaps;
        }
        next_feed_sample_ = block->first_sample + block->frames;
        const std::span<const float> left(left_.data(), block->frames);
        const std::span<const float> right(right_.data(), block->frames);
        if (!encoders_) {
            continue;
        }
        if (!encoders_->start_position) {
            auto& held = encoders_->held;
            held.push_back(Encoders::HeldBlock{
                block->first_sample, {left.begin(), left.end()}, {right.begin(), right.end()}});
            if (held.size() > kHeldAudioBlocks) {
                held.pop_front();
            }
            continue;
        }
        record_block(block->first_sample, left, right);
    }
}

void VideoRecorder::record_block(std::uint64_t first_sample, std::span<const float> left,
                                 std::span<const float> right) {
    Encoders& e = *encoders_;
    const auto plan = plan_recording_audio(e.next_audio, first_sample, left.size());
    if (plan.broken) {
        fail_encoders(VideoIoError::kEncodeFailed);
        return;
    }
    if (plan.silence_frames > 0) {
        stats_.silence_frames += plan.silence_frames;
        encode_silence(plan.silence_frames);
    }
    if (!encoders_ || plan.take_frames == 0) {
        return;
    }
    const std::size_t count = plan.take_frames;
    for (std::size_t i = 0; i < count; ++i) {
        interleaved_[2 * i] = left[plan.skip_frames + i];
        interleaved_[2 * i + 1] = right[plan.skip_frames + i];
    }
    encode_audio(std::span<const float>(interleaved_.data(), count * kAudioFeedChannels),
                 first_sample + plan.skip_frames);
}

void VideoRecorder::encode_silence(std::uint64_t frames) {
    // 無音は作業領域を 0 にして、ブロックの大きさずつ渡す（大きな区間でも確保を増やさない）。
    while (frames > 0 && encoders_) {
        const auto count =
            static_cast<std::size_t>(std::min<std::uint64_t>(frames, kAudioFeedFramesPerSlot));
        std::fill_n(interleaved_.begin(), count * kAudioFeedChannels, 0.0F);
        encode_audio(std::span<const float>(interleaved_.data(), count * kAudioFeedChannels),
                     encoders_->next_audio);
        frames -= count;
    }
}

void VideoRecorder::encode_audio(std::span<const float> interleaved, std::uint64_t position) {
    Encoders& e = *encoders_;
    auto encoded = e.audio->encode(interleaved, static_cast<std::int64_t>(position));
    if (!encoded) {
        fail_encoders(VideoIoError::kEncodeFailed);
        return;
    }
    e.next_audio = position + interleaved.size() / kAudioFeedChannels;
    for (const auto& frame : encoded.value()) {
        deliver_audio(frame);
    }
}

void VideoRecorder::push_chunk(const std::optional<RecordingChunk>& chunk) {
    if (!chunk) {
        return;
    }
    backlog_.fetch_add(chunk->duration, std::memory_order_acq_rel);
    post(ChunkJob{session_->id, chunk->bytes, chunk->duration});
}

void VideoRecorder::finish() {
    push_chunk(session_->muxer.finish());
    post(CloseJob{session_->id});
    session_.reset();
}

void VideoRecorder::fail(RecordingFailure failure) {
    if (!session_) {
        return;
    }
    post(AbortJob{session_->id, failure});
    session_.reset();
}

// --- 書き出しスレッド ---

bool VideoRecorder::write_step() {
    std::optional<WriterJob> job;
    {
        const std::lock_guard lock(jobs_mutex_);
        if (jobs_.empty()) {
            return false;
        }
        job = std::move(jobs_.front());
        jobs_.pop_front();
    }
    std::visit(
        [this](auto& j) {
            using T = std::decay_t<decltype(j)>;
            if constexpr (std::is_same_v<T, OpenJob>) {
                open_file(j);
            } else if constexpr (std::is_same_v<T, ChunkJob>) {
                write_chunk(j);
                backlog_.fetch_sub(j.duration, std::memory_order_acq_rel);
            } else if constexpr (std::is_same_v<T, CloseJob>) {
                close_file(j);
            } else if constexpr (std::is_same_v<T, AbortJob>) {
                // ファイルを開けなかったか、書き出しスレッドが先に失敗で閉じていれば、
                // 知らせは済んでいる。
                if (file_ && file_session_ == j.session) {
                    abort_file(j.session, j.failure);
                }
            } else {
                static_assert(std::is_same_v<T, RecoverJob>);
                recover_file(j);
            }
        },
        *job);
    return true;
}

void VideoRecorder::open_file(const OpenJob& job) {
    file_session_ = job.session;
    file_path_ = job.path;
    auto file = ports_.storage.create(job.path);
    if (!file) {
        failed_session_.store(job.session, std::memory_order_release);
        report(VideoRecordingReport{job.path, RecordingEvent::kFailed, failure_of(file.error())});
        return;
    }
    file_ = std::move(file).value();
    report(VideoRecordingReport{job.path, RecordingEvent::kStarted, std::nullopt});
}

void VideoRecorder::write_chunk(const ChunkJob& job) {
    if (!file_ || file_session_ != job.session) {
        return;
    }
    if (const auto written = file_->write(job.bytes); !written) {
        abort_file(job.session, failure_of(written.error()));
    }
}

void VideoRecorder::close_file(const CloseJob& job) {
    if (!file_ || file_session_ != job.session) {
        return;
    }
    const auto closed = file_->close();
    file_.reset();
    if (!closed) {
        // 閉じられなかったファイルは目印を残し、次の起動時の復旧に任せる。
        report(VideoRecordingReport{file_path_, RecordingEvent::kFailed,
                                    RecordingFailure::kWriteFailed});
        return;
    }
    static_cast<void>(ports_.storage.clear_marker(file_path_));
    report(VideoRecordingReport{file_path_, RecordingEvent::kStopped, std::nullopt});
}

void VideoRecorder::abort_file(std::uint64_t session, RecordingFailure failure) {
    failed_session_.store(session, std::memory_order_release);
    // 書きかけのフラグメントを切り詰め、そこまでを再生できるファイルにして閉じる。
    const auto outcome = truncate_to_last_fragment(*file_);
    file_.reset();
    if (outcome != RecoveryOutcome::kFailed) {
        static_cast<void>(ports_.storage.clear_marker(file_path_));
    }
    report(VideoRecordingReport{file_path_, RecordingEvent::kFailed, failure});
}

void VideoRecorder::recover_file(const RecoverJob& job) {
    auto file = ports_.storage.open(job.path);
    if (!file) {
        report(VideoRecoveryReport{job.path, RecoveryOutcome::kFailed});
        return;
    }
    const auto outcome = truncate_to_last_fragment(*file.value());
    // 読めない（頭が書けていない）ファイルも、次の起動で同じ結果を繰り返さないよう目印を消す。
    // 開けない、切り詰められないときは、次の起動で試し直せるよう目印を残す。
    if (outcome != RecoveryOutcome::kFailed) {
        static_cast<void>(ports_.storage.clear_marker(job.path));
    }
    report(VideoRecoveryReport{job.path, outcome});
}

// --- どのスレッドからも ---

void VideoRecorder::post(WriterJob job) {
    const std::lock_guard lock(jobs_mutex_);
    jobs_.push_back(std::move(job));
}

void VideoRecorder::report(RecorderReport report) {
    const std::lock_guard lock(reports_mutex_);
    reports_.push_back(std::move(report));
}

}  // namespace vocroz::video
