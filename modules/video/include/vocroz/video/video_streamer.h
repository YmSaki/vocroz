// SPDX-License-Identifier: AGPL-3.0-only
//
// pa-video の中の映像の外部出力（docs/adr/0046-video-architecture.md の「外部出力」
// 「フレームを捨てる規則」）。
//
// - 送信スレッド（send_step()）が受信側に SRT の caller として接続し（StreamPublisherFactory）、
//   MPEG-TS に多重化して送る（StreamPublisher）。接続を待つ間も、送信が詰まっても、エンコード
//   スレッドとほかのスレッドは待たない
// - エンコーダーは録画と共有する（VideoRecorder が持つ）。接続している間だけ media_request() が
//   キャンバスを返し、エンコードスレッドは録画していなくてもエンコーダーを動かして、圧縮した
//   フレームを push_video() と push_audio() で渡す。接続した直後は IDR を求め、最初の IDR から送る
// - タイムスタンプ（エンジンのサンプル位置、48 kHz）は 90 kHz に 15/8 倍で換算する。送り始めの
//   IDR を基準にし、PTS は kInitialPts から始める（PCR が PTS より前に下がっても負にならないよう）
// - 送信のバッファがいっぱいなら、次の IDR フレームまで映像を捨て（FrameDropPolicy::
//   decide_publish()）、IDR を求める。送信スレッドが遅れて待ち行列が kMaxQueuedSeconds を超えても
//   同じく捨てる。捨てている間の音声も捨てる
// - 接続が切れたら（受信側が止まったなど）止めて kConnectionLost で知らせる。自動ではつなぎ直さない
//   （受信側の状態をオペレーターが確かめてから出す。初期ミュートと同じ考え方）
// - 接続テスト（test()）は、接続できるかだけを確かめてすぐに切る
// - 結果は take_reports() でコントロールスレッドが受け取り、pa-engine へ送る
//
// 音声は止めない: 外部出力の失敗はどれも外部出力だけを止める。
// OS に依存しないので、Linux の CI でフェイクを使って単体テストする。
#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <variant>
#include <vector>

#include "vocroz/video/link_messages.h"
#include "vocroz/video/ports/audio_encoder.h"
#include "vocroz/video/ports/stream_publisher_factory.h"
#include "vocroz/video/ports/video_encoder.h"
#include "vocroz/video/stream_output.h"
#include "vocroz/video/video_canvas.h"

namespace vocroz::video {

namespace wire {
class MpegTsMuxer;
}  // namespace wire

/// 外部出力の観測値（累計）。
struct VideoStreamerStats {
    /// 送ったバイト数。
    std::uint64_t sent_bytes = 0;
    /// 送らずに捨てた映像と音声のフレーム（送信が詰まった、待ち行列が長すぎた、最初の IDR の前）。
    std::uint64_t dropped_video = 0;
    std::uint64_t dropped_audio = 0;

    friend bool operator==(const VideoStreamerStats&, const VideoStreamerStats&) = default;
};

/// 映像の外部出力。
/// スレッド安全性: 関数ごとに呼ぶスレッドを書く。破棄は送信スレッドとエンコードスレッドを止めて
/// から行う。
class VideoStreamer {
public:
    /// 送信スレッドの待ち行列に溜めてよい映像の長さ（秒）。超えたら次の IDR まで捨てる。
    /// SRT の latency の上限より短くすると受信側の遅れが延びずに済むが、受信側の再送の待ちで
    /// 送信が一時的に止まることがあるので、エンコーダーの IDR の間隔（1 秒）の 2 倍にする。
    static constexpr std::int64_t kMaxQueuedSeconds = 2;
    /// 送り始めの PTS（90 kHz の刻みで 1 秒）。
    static constexpr std::uint64_t kInitialPts = 90000;

    /// 使う部品。どれもこのオブジェクトより長く生存させる。
    struct Ports {
        StreamPublisherFactory& publishers;
    };

    explicit VideoStreamer(Ports ports);
    VideoStreamer(const VideoStreamer&) = delete;
    VideoStreamer& operator=(const VideoStreamer&) = delete;
    ~VideoStreamer();

    // --- コントロールスレッド ---

    /// 外部出力を始める。送信中なら、今の送信を止めてから（kStopped を知らせて）つなぎ直す。
    /// 結果は kStarted か kFailed で知らせる。
    /// @param target 宛先（is_valid_stream_target() を満たす）
    /// @param canvas 合成の大きさとフレームレート（エンコーダーの大きさ）
    void start(const StreamTarget& target, const VideoCanvas& canvas);

    /// 外部出力を止める。まだ送信スレッドが取り込んでいない開始の求めは取り消し、止まったと
    /// 知らせる。送っていなければ何もしない。
    void stop();

    /// 接続テストを行う。結果は kTestSucceeded か kTestFailed で知らせる。
    /// @param target 宛先（is_valid_stream_target() を満たす）
    void test(const StreamTarget& target);

    /// 知らせを取り出す（起きた順）。
    [[nodiscard]] std::vector<VideoStreamReport> take_reports();

    /// 送信中（接続を待っている間を含む）なら true。
    [[nodiscard]] bool active() const;

    // --- エンコードスレッド ---

    /// 圧縮したフレームを求めているなら、そのキャンバス。受信側に接続している間だけ返す。
    [[nodiscard]] std::optional<VideoCanvas> media_request() const;

    /// IDR を求められていれば true を返し、求めを消す。
    [[nodiscard]] bool take_idr_request();

    /// 圧縮した映像と音声を渡す。接続していなければ捨てる。待たない。
    void push_video(const EncodedVideoFrame& frame);
    void push_audio(const EncodedAudioFrame& frame);

    /// エンコーダーを作れないか、エンコードに失敗した。外部出力を止めて知らせる。
    void fail_media(StreamFailure failure);

    // --- 送信スレッド ---

    /// 仕事を 1 つ行う（接続、切断、接続テスト、待ち行列のフレームの送信）。接続を待つ間は
    /// ブロックする。
    /// @return 仕事をしたら true（続けて呼ぶ）。なければ false（少し待ってから呼ぶ）
    bool send_step();

    /// 観測値。送信スレッドから呼ぶ。
    [[nodiscard]] const VideoStreamerStats& stats() const noexcept {
        return stats_;
    }

private:
    struct StartCommand {
        StreamTarget target;
        VideoCanvas canvas;
    };
    struct StopCommand {};
    struct TestCommand {
        StreamTarget target;
    };
    using Command = std::variant<StartCommand, StopCommand, TestCommand>;
    using Media = std::variant<EncodedVideoFrame, EncodedAudioFrame>;

    // 送信スレッド。
    void run(const StartCommand& command);
    void run_test(const TestCommand& command);
    void disconnect();
    void fail(StreamFailure failure);
    void send_media(const Media& media);
    void send_video(const EncodedVideoFrame& frame);
    void send_audio(const EncodedAudioFrame& frame);
    [[nodiscard]] bool send_packets();
    [[nodiscard]] std::uint64_t to_pts(std::int64_t timestamp) const noexcept;
    // どのスレッドからも。
    void report(StreamEvent event, std::optional<StreamFailure> failure = std::nullopt);
    // mutex_ を持って呼ぶ。待ち行列を空にし、次の IDR まで捨てる。
    void drop_queue_locked();

    Ports ports_;

    // --- どのスレッドからも（mutex_ で守る） ---
    mutable std::mutex mutex_;
    std::deque<Command> commands_;
    /// 開始の求めを受けてから、止める（か失敗する）まで true。
    bool active_ = false;
    /// 受信側に接続している間のキャンバス。
    std::optional<VideoCanvas> connected_canvas_;
    bool idr_requested_ = false;
    /// 待ち行列を捨てた（送信スレッドは次の IDR まで捨てる）。
    bool resync_ = false;
    std::deque<Media> queue_;
    /// エンコードスレッドが知らせた失敗（送信スレッドが止めて知らせる）。
    std::optional<StreamFailure> media_failure_;
    std::uint64_t queue_dropped_video_ = 0;
    std::uint64_t queue_dropped_audio_ = 0;
    std::vector<VideoStreamReport> reports_;

    // --- 送信スレッドだけが触る ---
    std::unique_ptr<StreamPublisher> publisher_;
    std::unique_ptr<wire::MpegTsMuxer> muxer_;
    /// 送り始めの IDR のタイムスタンプ。まだ送っていなければ std::nullopt。
    std::optional<std::int64_t> base_;
    bool dropping_until_idr_ = true;
    std::vector<std::uint8_t> packets_;
    VideoStreamerStats stats_;
};

}  // namespace vocroz::video
