// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のプロセス（pa-video）の起動、死活監視、再起動（docs/adr/0046-video-architecture.md）。
// session の VideoProcessControl を実装し、コントロールスレッドで動く。
//
// - 起動: 映像のプロセスを必要とする最初のコマンド（ensure_started()）で起動し、以後は
//   pa-engine の終了まで動かし続ける。
// - 死活監視: pa-video は接続したら hello を、以後 500 ms ごとに heartbeat を送る。起動から
//   kVideoStartTimeout のうちに hello が来ないか、heartbeat が 3 秒途切れたら、ハングとみなして
//   終わらせる。プロセスが終わったことは周期処理で調べる。
// - 再起動: 異常終了とハングのあとは自動で起動し直す。5 分の間に 3 回を超えたら止め、状態を
//   FAILED にして知らせる。restart()（オペレーターの操作）でだけ起動し直す。音を出さない
//   pa-video は、起動し直しても音が出たり止まったりしないので、自動で戻してプレビューと
//   キャプチャを早く戻す。原因が解消しないときに起動を繰り返さないよう、回数に上限を置く。
//
// - 状態の送り直し: 番組の状態（update_state()）とプレビューの購読（set_preview_enabled()）は
//   最新の値を覚えておき、pa-video が接続（hello）するたびに送り直す。pa-video は状態を持たない
//   ので、起動し直しても前と同じ番組を描ける。
// - pa-video からの知らせ: ソースの取り込みの状態は Listener で session へ渡す。プレビューは
//   最新の 1 枚だけを持ち、コントロールスレッドの周期で take_preview() で取り出して UI へ送る
//   （UI への送信が追い付かなくても、古いプレビューを溜めない）。
//
// pa-video の状態はすべてここで扱い、音声の処理（Mixer、オーディオスレッド）には触れない。
// pa-video が落ちてもハングしても、オーディオスレッドが待つ経路はない（共有メモリのリングへの
// 書き込みは待たない。AudioFeedWriter）。
#pragma once

#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "vocroz/common/ports/clock.h"
#include "vocroz/common/ports/logger.h"
#include "vocroz/common/result.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/session/ports/video_process_control.h"
#include "vocroz/video/link_messages.h"
#include "vocroz/video/program_state.h"
#include "vocroz/video/source_status.h"

#include "video_process_launcher.h"

namespace vocroz::engine {

/// 起動してから hello を待つ上限。過ぎたら起動に失敗した（ハングした）とみなす。
/// プロセスの起動とパイプへの接続は通常 1 秒もかからないが、ウイルス対策ソフトの検査などで
/// 初回の起動が遅れても、誤って失敗にしない長さにする。
inline constexpr std::chrono::milliseconds kVideoStartTimeout{10000};

/// 自動の再起動を数える期間。
inline constexpr std::chrono::minutes kVideoRestartWindow{5};

/// kVideoRestartWindow のうちに自動で再起動する回数の上限。超えたら FAILED にする。
inline constexpr std::size_t kVideoMaxRestarts = 3;

/// 終了の求め（shutdown）を送ってから、pa-video が自分で終わるのを待つ上限。
/// 過ぎたら強制的に終わらせる。pa-engine の終了を長く待たせない長さにする。
inline constexpr std::chrono::milliseconds kVideoStopTimeout{1000};

/// 映像のプロセスの監視。
/// スレッド安全性: すべてのメンバー関数をコントロールスレッドから呼ぶ。
class VideoProcessSupervisor final : public session::VideoProcessControl {
public:
    /// 状態の変化の知らせ先。どちらもコントロールスレッドで呼ぶ。
    struct Listener {
        /// 状態が変わった。STARTING は起動の直前に知らせるので、呼び出し側はここで pa-video が
        /// 使う資源（音声のストリームタップ）を用意できる。
        std::function<void(control_protocol::VideoProcessState)> on_state_changed;
        /// 自動の再起動の上限を超えて FAILED になった（video_process_failed の通知）。
        std::function<void()> on_failed;
        /// pa-video がソースの取り込みの状態を知らせた（session の on_video_source_event へ渡す）。
        std::function<void(const std::string& source_id, video::SourceStatusEvent event)>
            on_source_event;
        /// pa-video が録画の開始、停止、失敗を知らせた（session の on_video_recording_report へ）。
        std::function<void(const video::VideoRecordingReport& report)> on_recording_report;
        /// pa-video が復旧の結果を知らせた（session の on_video_recovery_report へ）。
        std::function<void(const video::VideoRecoveryReport& report)> on_recovery_report;
        /// pa-video が外部出力の開始、停止、失敗、接続テストの結果を知らせた（session の
        /// on_video_stream_report へ）。
        std::function<void(const video::VideoStreamReport& report)> on_stream_report{};
    };

    /// メディアフォルダの下にテイクのフォルダを作り、録画のファイルを決める関数。
    using RecordingTargetFactory = std::function<
        common::Result<session::VideoRecordingTarget, control_protocol::VideoRecorderResult>(
            const std::string& media_folder)>;

    /// 使う部品。どれもこのオブジェクトより長く生存させる。
    struct Ports {
        VideoProcessLauncher& launcher;
        /// pa-video との制御のパイプ（pa-engine がサーバー）。
        control_protocol::MessageChannel& link;
        const common::Clock& clock;
        common::Logger& logger;
        /// 録画のテイクのフォルダの作成。空なら録画の開始は FOLDER_UNAVAILABLE で失敗する。
        RecordingTargetFactory recording_targets{};
    };

    VideoProcessSupervisor(Ports ports, Listener listener);
    VideoProcessSupervisor(const VideoProcessSupervisor&) = delete;
    VideoProcessSupervisor& operator=(const VideoProcessSupervisor&) = delete;
    /// pa-video が動いていれば止める。状態の変化は知らせない（先に stop() を呼ぶ）。
    ~VideoProcessSupervisor() override;

    // --- session::VideoProcessControl ---
    void ensure_started() override;
    void restart() override;
    void update_state(const video::VideoProgramState& state) override;
    void set_preview_enabled(bool enabled) override;
    /// 動いていればすぐに、起動中なら接続したときに録画を求める。起動し直しをまたいで覚えておき、
    /// 自動の再起動の上限を超えて FAILED になったら捨てる。
    [[nodiscard]] common::Result<session::VideoRecordingTarget,
                                 control_protocol::VideoRecorderResult>
    start_recording(const std::string& media_folder) override;
    void stop_recording() override;
    void recover_recording(const std::string& path) override;
    /// 動いていればすぐに、起動中なら接続したときに、外部出力の求めを受けた順に送る。起動し直しを
    /// またいで覚えておき、自動の再起動の上限を超えて FAILED になったら捨てる。宛先は記録しない
    /// （passphrase を含むため）。
    void start_stream(const video::StreamTarget& target) override;
    void stop_stream() override;
    void test_stream(const video::StreamTarget& target) override;

    /// pa-video からのメッセージを受け取る。パイプの受信スレッドから、コントロールスレッドへ
    /// 移してから呼ぶ。不正なメッセージは捨てて記録する。
    /// @param message 1 メッセージ分の JSON（未検証）
    void on_link_message(std::string_view message);

    /// 周期処理。プロセスの終了と、hello と heartbeat の途切れを調べる。
    /// kHeartbeatTimeout より十分短い間隔（コントロールスレッドの周期）で呼ぶ。
    void tick();

    /// 最新のプレビュー（JPEG の Base64）を取り出す。前に取り出してから届いていなければ、
    /// 購読していなければ std::nullopt。
    [[nodiscard]] std::optional<std::string> take_preview();

    /// pa-video を止める（pa-engine の終了）。終了を求めて kVideoStopTimeout まで待ち、
    /// 終わらなければ強制的に終わらせる。状態は STOPPED にする。
    void stop();

    /// 今の状態。
    [[nodiscard]] control_protocol::VideoProcessState state() const noexcept override {
        return state_;
    }

private:
    void launch();
    // 終了を求め、終わらなければ強制的に終わらせる。状態は変えない。
    void stop_process();
    // pa-video が使えなくなった（異常終了、ハング、起動の失敗）。上限の内なら起動し直す。
    void handle_failure(std::string_view reason);
    void set_state(control_protocol::VideoProcessState state);
    // 接続した pa-video に、覚えている番組の状態とプレビューの購読を送る。
    void send_all();
    void send(const video::EngineToVideoMessage& message);

    Ports ports_;
    Listener listener_;
    control_protocol::VideoProcessState state_ = control_protocol::VideoProcessState::kStopped;
    std::unique_ptr<VideoProcess> process_;
    // STARTING では hello を、RUNNING では次の heartbeat を待つ期限。
    common::Clock::TimePoint deadline_{};
    // 自動で再起動した時刻（kVideoRestartWindow より古いものは捨てる）。
    std::deque<common::Clock::TimePoint> restarts_;
    // pa-video へ送る、最新の番組の状態。まだ伝えられていなければ std::nullopt。
    std::optional<video::VideoProgramState> program_state_;
    bool preview_enabled_ = false;
    // 接続を待っている録画の開始の求め（ファイルのパス）。
    std::optional<std::string> pending_recording_start_;
    // 接続を待っている復旧の求め（ファイルのパス）。
    std::vector<std::string> pending_recoveries_;
    // 接続を待っている外部出力の求め（開始、停止、接続テスト）。受けた順に送る。pa-video は開始の
    // 求めごとに終わりの知らせを返し、session はその数で古い知らせを見分けるので、停止で開始を
    // 取り消さずにそのまま送る。
    std::vector<video::EngineToVideoMessage> pending_streams_;
    std::optional<std::string> latest_preview_;
};

}  // namespace vocroz::engine
