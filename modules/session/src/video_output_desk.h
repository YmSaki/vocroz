// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の外部出力（entity video_output。SRT 上の MPEG-TS）の状態とコマンドの適用
// （docs/adr/0046-video-architecture.md）。送信は映像のプロセス（pa-video）が行い、ここは開始、
// 停止、接続テストの求めと、pa-video からの知らせの反映、UI への状態と通知だけを行う。
// - 起動時と映像のプロセスの再起動の後は STOPPED。送信の開始はオペレーターの操作でだけ行う
// - 設定と passphrase は止めている間だけ変えられる（送信中の宛先や鍵を黙って変えない）
// - 送信と接続テストは、宛先と passphrase がそろっているときだけ始められる（平文では送らない）
// - 失敗（名前解決、接続、受信側の拒否、切断、エンコーダーがない、映像のプロセスの異常終了）は
//   どれも外部出力だけを止め、STOPPED と結果（last_result）と通知で知らせる。音声と録画は止めない
// 設定と passphrase の保存は呼び出し側（HostCommandHandler）が行う。
// 映像の録画（VideoRecorderDesk）とは別のクラスにする。宛先と接続の扱いが録画のファイルの扱いと
// 変わる理由が違うため。
#pragma once

#include <optional>
#include <string>

#include "vocroz/common/result.h"
#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/control_protocol/video_entities.h"
#include "vocroz/session/ports/ui_event_sink.h"
#include "vocroz/session/ports/video_process_control.h"
#include "vocroz/video/link_messages.h"
#include "vocroz/video/stream_output.h"

namespace vocroz::session {

/// 映像の外部出力。
/// スレッド安全性: コントロールスレッドからだけ使う。
class VideoOutputDesk {
public:
    /// コマンドの結果。適用した後の revision か、拒否の理由。
    using CommandResult = common::Result<control_protocol::Revision, control_protocol::ErrorCode>;

    /// @param ui      通知の送り先。このオブジェクトより長く生存させる
    /// @param process 映像のプロセスへの求めの送り先。このオブジェクトより長く生存させる
    VideoOutputDesk(UiEventSink& ui, VideoProcessControl& process);
    ~VideoOutputDesk();
    VideoOutputDesk(const VideoOutputDesk&) = delete;
    VideoOutputDesk& operator=(const VideoOutputDesk&) = delete;

    /// 今の状態。
    [[nodiscard]] const control_protocol::VideoOutput& info() const noexcept {
        return info_;
    }

    /// 接続中か送信中なら true（キャンバスの変更を断るのに使う）。
    [[nodiscard]] bool active() const noexcept;

    /// 保存した設定と passphrase を戻す（起動時に 1 回だけ呼ぶ）。止めた状態のままで、revision は
    /// 進めない。受け付けられない値（制御文字、範囲の外）は未設定に戻す。
    /// @param config     保存した設定
    /// @param passphrase 保存した passphrase。なければ std::nullopt
    /// @return 受け付けられない値を未設定に戻したら true
    bool restore(const control_protocol::VideoOutputConfig& config,
                 std::optional<std::string> passphrase);

    /// 設定を変える。変わらなければ何もせず、今の revision を返す。
    /// @return 止めていないか、ホスト名か stream ID に制御文字があれば INVALID_STATE
    [[nodiscard]] CommandResult set_config(const control_protocol::VideoOutputConfig& config);

    /// passphrase を変える。同じ値を設定し直しても revision を進める（passphrase は UI に返さない
    /// ので、UI からは同じかどうかを見分けられず、受け付けたことだけを示す）。
    /// @return 止めていないか、passphrase として受け付けられなければ INVALID_STATE
    [[nodiscard]] CommandResult set_passphrase(const std::string& passphrase);

    /// 送信を開始か停止する。今と同じ状態なら何もせず、今の revision を返す（接続テスト中の停止も
    /// 何もしない）。開始は映像のプロセスを起動し（止まっていれば）、CONNECTING
    /// にして接続を求める。 映像のプロセスを起動できない（FAILED
    /// か、用意できていない）なら、STOPPED のまま PROCESS_FAILED
    /// を知らせる（コマンドは受け付ける）。
    /// @return 開始で、宛先か passphrase が未設定か、接続テスト中なら INVALID_STATE
    [[nodiscard]] CommandResult set_running(bool running);

    /// 接続テストを始める。映像のプロセスを起動できなければ、STOPPED のまま PROCESS_FAILED
    /// を知らせる。
    /// @return 止めていないか、宛先か passphrase が未設定なら INVALID_STATE
    [[nodiscard]] CommandResult test();

    /// 映像のプロセスから外部出力の知らせが届いた。今の求めのものでなければ（止めた後の古い知らせ）
    /// 何もしない。
    void on_report(const video::VideoStreamReport& report);

    /// 映像のプロセスの状態が変わった。動いていた映像のプロセスが止まったか、FAILED になったら、
    /// 外部出力と接続テストを PROCESS_FAILED で止める（再起動の後も自動では再開しない）。
    void on_process_state(control_protocol::VideoProcessState state);

    /// 今の状態を UI に送る（UI の接続時と、変わったとき）。
    void publish() const;

private:
    /// 宛先と passphrase がそろっていれば、pa-video へ渡す宛先を作る。
    [[nodiscard]] std::optional<video::StreamTarget> target() const;
    /// 映像のプロセスを起動する（止まっていれば）。求めを送れる状態（起動中か動いている）なら
    /// true。
    [[nodiscard]] bool start_process();
    /// 止めた状態にし、結果を記録して知らせる。
    void finish(control_protocol::VideoOutputResult result);
    /// 覚えている passphrase をゼロで上書きしてから捨てる。
    void wipe_passphrase() noexcept;

    UiEventSink& ui_;
    VideoProcessControl& process_;
    control_protocol::VideoOutput info_;
    std::optional<std::string> passphrase_;
    /// 終わりの知らせ（kStopped か kFailed）がまだ届いていない開始の求めの数。止めてすぐに始め
    /// 直したとき、前の求めの知らせを今の求めのものと取り違えないために数える。
    int pending_starts_ = 0;
    /// 結果がまだ届いていない接続テストの求めの数。
    int pending_tests_ = 0;
    /// 映像のプロセスが RUNNING なのを見たか。動いていたプロセスが止まると、送った求めの知らせは
    /// もう届かない。
    bool process_running_ = false;
};

/// 映像のプロセスの外部出力の失敗の理由を、UI の結果に直す。
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] control_protocol::VideoOutputResult video_output_result_of(
    video::StreamFailure failure) noexcept;

}  // namespace vocroz::session
