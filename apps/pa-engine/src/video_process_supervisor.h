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
// pa-video の状態はすべてここで扱い、音声の処理（Mixer、オーディオスレッド）には触れない。
// pa-video が落ちてもハングしても、オーディオスレッドが待つ経路はない（共有メモリのリングへの
// 書き込みは待たない。AudioFeedWriter）。
#pragma once

#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <string_view>

#include "vocroz/common/ports/clock.h"
#include "vocroz/common/ports/logger.h"
#include "vocroz/control_protocol/ports/message_channel.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/session/ports/video_process_control.h"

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
    };

    /// 使う部品。どれもこのオブジェクトより長く生存させる。
    struct Ports {
        VideoProcessLauncher& launcher;
        /// pa-video との制御のパイプ（pa-engine がサーバー）。
        control_protocol::MessageChannel& link;
        const common::Clock& clock;
        common::Logger& logger;
    };

    VideoProcessSupervisor(Ports ports, Listener listener);
    VideoProcessSupervisor(const VideoProcessSupervisor&) = delete;
    VideoProcessSupervisor& operator=(const VideoProcessSupervisor&) = delete;
    /// pa-video が動いていれば止める。状態の変化は知らせない（先に stop() を呼ぶ）。
    ~VideoProcessSupervisor() override;

    // --- session::VideoProcessControl ---
    void ensure_started() override;
    void restart() override;

    /// pa-video からのメッセージを受け取る。パイプの受信スレッドから、コントロールスレッドへ
    /// 移してから呼ぶ。不正なメッセージは捨てて記録する。
    /// @param message 1 メッセージ分の JSON（未検証）
    void on_link_message(std::string_view message);

    /// 周期処理。プロセスの終了と、hello と heartbeat の途切れを調べる。
    /// kHeartbeatTimeout より十分短い間隔（コントロールスレッドの周期）で呼ぶ。
    void tick();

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

    Ports ports_;
    Listener listener_;
    control_protocol::VideoProcessState state_ = control_protocol::VideoProcessState::kStopped;
    std::unique_ptr<VideoProcess> process_;
    // STARTING では hello を、RUNNING では次の heartbeat を待つ期限。
    common::Clock::TimePoint deadline_{};
    // 自動で再起動した時刻（kVideoRestartWindow より古いものは捨てる）。
    std::deque<common::Clock::TimePoint> restarts_;
};

}  // namespace vocroz::engine
