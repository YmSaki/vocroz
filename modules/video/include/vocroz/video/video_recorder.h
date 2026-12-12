// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video の中の録画（docs/adr/0046-video-architecture.md の「エンコーダー」「A/V 同期」
// 「コンテナと異常終了からの復旧」「フレームを捨てる規則」）。
//
// - エンコードスレッド（encode_step()）は、共有メモリのリング（AudioFeedReader）を読み続け、
//   サンプル位置と QPC の組を SampleClockMapper に足す。録画していない間は、読んだ音声を捨てる
// - 録画を始めたら、エンコーダーを作り、合成したフレームの待ち行列を開き、最初のフレームで
//   IDR を求める。合成したフレームの時刻（QPC）を写像でサンプル位置にしてタイムスタンプにする。
//   最初のフレームの位置を録画の始まりとし、音声はその位置から渡す（前は捨てる）
// - 音声の欠けた区間は無音で埋め、重なった部分は捨てる（plan_recording_audio()）。時間軸を保つ
// - 1 秒ごとに IDR を求め、フラグメントを 1 秒にする
// - 組み立てたバイト列（RecordingMuxer）は、録画の書き出しスレッドの待ち行列へ渡す。待ち行列が
//   4 秒分を超えたら（FrameDropPolicy::recording_stalled()）録画を止めて WRITE_STALLED で知らせる。
//   エンコードスレッドはディスクを待たない
// - 書き出しスレッド（write_step()）は、ファイルと目印を作り、書き、閉じる。正常に止めたら
//   索引（mfra）を書いて閉じ、目印を消す。書けなかったら、そこまでを最後の完全なフラグメントに
//   切り詰めて閉じ、目印を消す（そこまでは再生できる）
// - 異常終了で残った録画の復旧（recover()）も書き出しスレッドで行う
// - 結果は take_reports() でコントロールスレッドが受け取り、pa-engine へ送る
// - エンコーダーは外部出力（VideoStreamer）と共有する（GPU のエンコーダーは同時に開ける数に上限が
//   ある製品が多く、負荷も倍になるため）。エンコーダーは録画中か、外部出力が圧縮したフレームを
//   求めている（VideoStreamer::media_request()）間だけ持ち、どちらも終わったら破棄する。
//   すでに動いているエンコーダーで録画を始めるときは IDR を求め、録画はその IDR から始める
//   （RecordingMuxer が最初の IDR の前を捨て、音声はタイムスタンプで切りそろえる）
// - エンコーダーの失敗は録画と外部出力の両方を止める。書き出しの失敗と遅れは録画だけを止める
//
// 音声は止めない: 録画の失敗はどれも録画だけを止め、リングの読み取りは続ける。
// OS に依存しないので、Linux の CI でフェイクを使って単体テストする。
#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "vocroz/video/audio_feed_reader.h"
#include "vocroz/video/composed_frame_queue.h"
#include "vocroz/video/link_messages.h"
#include "vocroz/video/ports/recording_encoder_factory.h"
#include "vocroz/video/ports/recording_storage.h"
#include "vocroz/video/recording_muxer.h"
#include "vocroz/video/sample_clock_mapper.h"
#include "vocroz/video/video_canvas.h"
#include "vocroz/video/video_streamer.h"

namespace vocroz::video {

/// 録画の音声のビットレート（AAC-LC、ステレオ）。
inline constexpr std::uint32_t kRecordingAudioBitrate = 256'000;

/// キャンバスに合わせた映像のビットレート（bps）。1080p30 は 8 Mbps、1080p60 は 12 Mbps、
/// 720p30 は 4 Mbps、720p60 は 6 Mbps。
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] std::uint32_t recording_video_bitrate(const VideoCanvas& canvas) noexcept;

/// 録画の観測値（累計）。
struct VideoRecorderStats {
    /// リングから読んだブロックと、サンプル位置が前のブロックの続きでなかった回数。
    std::uint64_t audio_blocks = 0;
    std::uint64_t audio_gaps = 0;
    /// 写像がまだなく、タイムスタンプを付けられずに捨てた映像のフレーム。
    std::uint64_t unmapped_frames = 0;
    /// 無音で埋めたフレーム数。
    std::uint64_t silence_frames = 0;

    friend bool operator==(const VideoRecorderStats&, const VideoRecorderStats&) = default;
};

/// pa-engine へ知らせる録画の結果。
using RecorderReport = std::variant<VideoRecordingReport, VideoRecoveryReport>;

/// 録画。
/// スレッド安全性: 関数ごとに呼ぶスレッドを書く。破棄はエンコードスレッドと書き出しスレッドを
/// 止めてから行う。
class VideoRecorder {
public:
    /// 録画を始めてから、最初のフレームを書けるまでの上限（秒）。写像（音声の時刻）がないか、
    /// 合成が止まっていて、ファイルの頭を書けないまま録画中に見えるのを避ける。
    static constexpr std::int64_t kStartTimeoutSeconds = 5;

    /// 使う部品。どれもこのオブジェクトより長く生存させる。
    struct Ports {
        /// 録画と外部出力の音声のリングの読み手（エンコードスレッドだけが読む）。
        AudioFeedReader& feed;
        /// 合成したフレームの待ち行列（VideoPipeline::encoder_queue()）。
        ComposedFrameQueue& frames;
        RecordingEncoderFactory& encoders;
        RecordingStorage& storage;
        /// エンコーダーを共有する外部出力。なければ nullptr（録画だけ）。
        VideoStreamer* streamer = nullptr;
    };

    /// @param ports         使う部品
    /// @param qpc_frequency QPC の 1 秒あたりの刻み数（正の値）
    VideoRecorder(Ports ports, std::int64_t qpc_frequency);
    VideoRecorder(const VideoRecorder&) = delete;
    VideoRecorder& operator=(const VideoRecorder&) = delete;
    ~VideoRecorder();

    // --- コントロールスレッド ---

    /// 録画を始める。録画中なら、始められなかったと知らせる（kFailed、kWriteFailed）。
    /// 前の録画を閉じている途中でも始められる（書き出しスレッドは前の録画を閉じてから開く）。
    /// @param path   録画のファイルの絶対パス（検証済み）
    /// @param canvas 合成の大きさとフレームレート
    void start(const std::string& path, const VideoCanvas& canvas);

    /// 録画を止める。録画していなければ何もしない。まだエンコードスレッドが取り込んでいない
    /// 開始の求めは取り消し、その録画は止まったと知らせる（kStopped。ファイルは作らない）。
    void stop();

    /// 異常終了で残った録画を復旧する。
    /// @param path 録画のファイルの絶対パス（検証済み）
    void recover(const std::string& path);

    /// 知らせを取り出す（起きた順）。
    [[nodiscard]] std::vector<RecorderReport> take_reports();

    // --- エンコードスレッド ---

    /// 周期処理（数 ms ごと）。リングを読み、録画中なら合成したフレームと音声をエンコードして
    /// 組み立て、書き出しの待ち行列へ渡す。
    /// @param now_qpc 今の QPC
    void encode_step(std::int64_t now_qpc);

    /// 観測値。エンコードスレッドから呼ぶ。
    [[nodiscard]] const VideoRecorderStats& stats() const noexcept {
        return stats_;
    }

    // --- 書き出しスレッド ---

    /// 書き出しの待ち行列の仕事を 1 つ行う。
    /// @return 仕事をしたら true（続けて呼ぶ）。待ち行列が空なら false（少し待ってから呼ぶ）
    bool write_step();

private:
    // 録画の仕事には、録画ごとの番号（session）を付ける。書き出しスレッドが失敗で閉じた後に
    // 届いた、その録画の残りの仕事を、次の録画のものと取り違えないため。
    struct OpenJob {
        std::uint64_t session = 0;
        std::string path;
    };
    struct ChunkJob {
        std::uint64_t session = 0;
        std::vector<std::uint8_t> bytes;
        std::int64_t duration = 0;
    };
    /// 正常に閉じる。
    struct CloseJob {
        std::uint64_t session = 0;
    };
    /// 失敗で止める。そこまでを切り詰めて閉じる。
    struct AbortJob {
        std::uint64_t session = 0;
        RecordingFailure failure = RecordingFailure::kEncodeFailed;
    };
    struct RecoverJob {
        std::string path;
    };
    using WriterJob = std::variant<OpenJob, ChunkJob, CloseJob, AbortJob, RecoverJob>;

    /// エンコードスレッドが持つ、録画と外部出力で共有するエンコーダーの状態。
    struct Encoders;
    /// エンコードスレッドが持つ、録画 1 回分の状態。
    struct Session;

    // エンコードスレッド。
    void take_commands(std::int64_t now_qpc);
    void begin(const std::string& path, const VideoCanvas& canvas, std::int64_t now_qpc);
    [[nodiscard]] common::Result<void, VideoIoError> open_encoders(const VideoCanvas& canvas);
    void update_stream();
    void release_idle_encoders();
    void fail_encoders(VideoIoError error);
    void deliver_video(const EncodedVideoFrame& frame);
    void deliver_audio(const EncodedAudioFrame& frame);
    void encode_frames();
    void read_feed();
    void record_block(std::uint64_t first_sample, std::span<const float> left,
                      std::span<const float> right);
    void encode_silence(std::uint64_t frames);
    void encode_audio(std::span<const float> interleaved, std::uint64_t position);
    void push_chunk(const std::optional<RecordingChunk>& chunk);
    void finish();
    void fail(RecordingFailure failure);
    // 書き出しスレッド。
    void open_file(const OpenJob& job);
    void write_chunk(const ChunkJob& job);
    void close_file(const CloseJob& job);
    void abort_file(std::uint64_t session, RecordingFailure failure);
    void recover_file(const RecoverJob& job);
    // どのスレッドからも。
    void post(WriterJob job);
    void report(RecorderReport report);

    Ports ports_;
    const std::int64_t qpc_frequency_;

    // --- コントロールスレッドが書き、エンコードスレッドが取り込む ---
    std::mutex command_mutex_;
    struct StartCommand {
        std::string path;
        VideoCanvas canvas;
    };
    std::optional<StartCommand> start_command_;
    bool stop_command_ = false;

    // --- エンコードスレッドだけが触る ---
    SampleClockMapper mapper_;
    std::unique_ptr<Encoders> encoders_;
    std::unique_ptr<Session> session_;
    /// 外部出力に圧縮したフレームを渡している。
    bool streaming_ = false;
    std::uint64_t next_session_ = 1;
    std::optional<std::uint64_t> next_feed_sample_;
    std::vector<float> left_;
    std::vector<float> right_;
    std::vector<float> interleaved_;
    VideoRecorderStats stats_;

    // --- 書き出しスレッドだけが触る ---
    std::unique_ptr<RecordingFile> file_;
    std::string file_path_;
    std::uint64_t file_session_ = 0;

    // --- どのスレッドからも ---
    std::mutex jobs_mutex_;
    std::deque<WriterJob> jobs_;
    /// 書き出しを待っている映像の長さ（kVideoTimescale の刻み）。
    std::atomic<std::int64_t> backlog_{0};
    /// 書き出しスレッドが書けなくなった録画の番号（エンコードスレッドがその録画をやめる）。
    std::atomic<std::uint64_t> failed_session_{0};
    std::mutex reports_mutex_;
    std::vector<RecorderReport> reports_;
};

}  // namespace vocroz::video
