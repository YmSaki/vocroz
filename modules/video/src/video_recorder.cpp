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

}  // namespace

std::uint32_t recording_video_bitrate(const VideoCanvas& canvas) noexcept {
    const bool full_hd = canvas.height >= kHeight1080;
    const bool high_rate = canvas.fps > kFps30;
    if (full_hd) {
        return high_rate ? kBitrate1080p60 : kBitrate1080p30;
    }
    return high_rate ? kBitrate720p60 : kBitrate720p30;
}

/// 録画 1 回分の、エンコードスレッドの状態。
struct VideoRecorder::Session {
    Session(std::uint64_t id_, std::string path_, std::unique_ptr<VideoEncoder> video_,
            std::unique_ptr<AudioEncoder> audio_, const RecordingMuxerSettings& settings,
            std::int64_t started_qpc_)
        : id(id_),
          path(std::move(path_)),
          video(std::move(video_)),
          audio(std::move(audio_)),
          muxer(settings),
          started_qpc(started_qpc_) {}

    struct HeldBlock {
        std::uint64_t first_sample = 0;
        std::vector<float> left;
        std::vector<float> right;
    };

    std::uint64_t id;
    std::string path;
    std::unique_ptr<VideoEncoder> video;
    std::unique_ptr<AudioEncoder> audio;
    RecordingMuxer muxer;
    std::int64_t started_qpc;
    /// 録画の始まり（最初のフレームのタイムスタンプ）。音声はこの位置から渡す。
    std::optional<std::int64_t> start_position;
    /// 次にエンコーダーに渡す音声のサンプル位置。
    std::uint64_t next_audio = 0;
    /// 次に IDR を求めるタイムスタンプ。
    std::int64_t next_idr = 0;
    /// 録画の始まりが決まる前に読んだ音声のブロック。
    std::deque<HeldBlock> held;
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
    if (const auto anchor = ports_.feed.read_anchor()) {
        mapper_.add(
            ClockPoint{anchor->counter, static_cast<std::int64_t>(anchor->sample_position)});
    }
    if (session_ && failed_session_.load(std::memory_order_acquire) == session_->id) {
        // 書き出しスレッドが書けずに閉じた（知らせも済んでいる）。エンコードをやめる。
        ports_.frames.close();
        session_.reset();
    }
    if (session_ && !session_->start_position &&
        now_qpc - session_->started_qpc > kStartTimeoutSeconds * qpc_frequency_) {
        fail(RecordingFailure::kEncodeFailed);
    }
    // 録画の始まり（最初のフレームの位置）を先に決めてから、音声を読む。
    if (session_) {
        encode_frames();
    }
    read_feed();
    if (session_ && FrameDropPolicy::recording_stalled(backlog_.load(std::memory_order_acquire))) {
        fail(RecordingFailure::kWriteStalled);
    }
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
    const auto bitrate = recording_video_bitrate(canvas);
    auto video = ports_.encoders.create_video_encoder(canvas, bitrate);
    if (!video) {
        report(VideoRecordingReport{path, RecordingEvent::kFailed, failure_of(video.error())});
        return;
    }
    auto audio = ports_.encoders.create_audio_encoder(kRecordingAudioBitrate);
    if (!audio) {
        report(VideoRecordingReport{path, RecordingEvent::kFailed, failure_of(audio.error())});
        return;
    }
    const RecordingMuxerSettings settings{canvas_size(canvas), canvas.fps, bitrate,
                                          kRecordingAudioBitrate, audio.value()->priming_samples()};
    session_ = std::make_unique<Session>(next_session_++, path, std::move(video).value(),
                                         std::move(audio).value(), settings, now_qpc);
    // 最初のフレームを IDR にし、そこからファイルを始める。
    session_->video->request_idr();
    post(OpenJob{session_->id, path});
    ports_.frames.open();
}

void VideoRecorder::encode_frames() {
    while (session_) {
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
        Session& s = *session_;
        if (!s.start_position) {
            s.start_position = *timestamp;
            s.next_audio = static_cast<std::uint64_t>(*timestamp);
            s.next_idr = *timestamp + kVideoTimescale;
        } else if (*timestamp >= s.next_idr) {
            // 1 秒ごとに IDR を求め、フラグメントを 1 秒にする。
            s.video->request_idr();
            s.next_idr = *timestamp + kVideoTimescale;
        }
        auto encoded = s.video->encode(composed->frame, *timestamp);
        if (!encoded) {
            fail(encoded.error() == VideoIoError::kDeviceLost ? RecordingFailure::kDeviceLost
                                                              : RecordingFailure::kEncodeFailed);
            return;
        }
        for (const auto& frame : encoded.value()) {
            auto chunk = s.muxer.add_video(frame);
            if (!chunk) {
                fail(RecordingFailure::kEncodeFailed);
                return;
            }
            push_chunk(chunk.value());
        }
    }
}

void VideoRecorder::read_feed() {
    if (session_ && session_->start_position) {
        // 始まりが決まる前に取っておいたブロックを先に渡す。
        while (session_ && !session_->held.empty()) {
            const auto block = std::move(session_->held.front());
            session_->held.pop_front();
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
        if (!session_) {
            continue;
        }
        if (!session_->start_position) {
            auto& held = session_->held;
            held.push_back(Session::HeldBlock{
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
    Session& s = *session_;
    const auto plan = plan_recording_audio(s.next_audio, first_sample, left.size());
    if (plan.broken) {
        fail(RecordingFailure::kEncodeFailed);
        return;
    }
    if (plan.silence_frames > 0) {
        stats_.silence_frames += plan.silence_frames;
        encode_silence(plan.silence_frames);
    }
    if (!session_ || plan.take_frames == 0) {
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
    while (frames > 0 && session_) {
        const auto count =
            static_cast<std::size_t>(std::min<std::uint64_t>(frames, kAudioFeedFramesPerSlot));
        std::fill_n(interleaved_.begin(), count * kAudioFeedChannels, 0.0F);
        encode_audio(std::span<const float>(interleaved_.data(), count * kAudioFeedChannels),
                     session_->next_audio);
        frames -= count;
    }
}

void VideoRecorder::encode_audio(std::span<const float> interleaved, std::uint64_t position) {
    Session& s = *session_;
    auto encoded = s.audio->encode(interleaved, static_cast<std::int64_t>(position));
    if (!encoded) {
        fail(RecordingFailure::kEncodeFailed);
        return;
    }
    s.next_audio = position + interleaved.size() / kAudioFeedChannels;
    for (const auto& frame : encoded.value()) {
        s.muxer.add_audio(frame);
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
    ports_.frames.close();
    push_chunk(session_->muxer.finish());
    post(CloseJob{session_->id});
    session_.reset();
}

void VideoRecorder::fail(RecordingFailure failure) {
    if (!session_) {
        return;
    }
    ports_.frames.close();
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
