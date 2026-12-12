// SPDX-License-Identifier: AGPL-3.0-only
//
// 番組の映像の録画（entity
// video_recorder）の状態とコマンドの適用（docs/adr/0046-video-architecture.md）。
// 録画の処理は映像のプロセス（pa-video）が行い、ここは開始と停止の求め、pa-video
// からの知らせの反映、 UI への状態と通知だけを行う。
// - 起動時は
// STOPPED。開始はテイクのフォルダを作ってから映像のプロセスに求め、止まっていれば起動する
// - 失敗（容量不足、書き出しの停滞、エンコーダーがない、映像のプロセスの異常終了など）はどれも録画
//   だけを止め、STOPPED と結果（last_result）と通知で知らせる。音声は止めない
// - 録画中か、閉じ終える前に映像のプロセスが落ちたら、次に接続したときにファイルの復旧を求める
//   （最後の完全な 1 秒までに切り詰める）
// 映像の番組（VideoDesk）とは別のクラスにする。録画の状態は番組の編集と変わる理由が違うため。
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/control_protocol/video_entities.h"
#include "vocroz/session/ports/ui_event_sink.h"
#include "vocroz/session/ports/video_process_control.h"
#include "vocroz/video/link_messages.h"

namespace vocroz::session {

/// 番組の映像の録画。
/// スレッド安全性: コントロールスレッドからだけ使う。
class VideoRecorderDesk {
public:
    /// コマンドの結果。適用した後の revision か、拒否の理由。
    using CommandResult = common::Result<control_protocol::Revision, control_protocol::ErrorCode>;

    /// @param ui      通知の送り先。このオブジェクトより長く生存させる
    /// @param process 映像のプロセスへの求めの送り先。このオブジェクトより長く生存させる
    VideoRecorderDesk(UiEventSink& ui, VideoProcessControl& process);

    /// 今の状態。
    [[nodiscard]] const control_protocol::VideoRecorder& info() const noexcept {
        return info_;
    }

    /// 録画中なら true（キャンバスの変更を断るのに使う）。
    [[nodiscard]] bool recording() const noexcept {
        return info_.state == control_protocol::VideoRecorderState::kRecording;
    }

    /// 録画を開始か停止する。今と同じ状態なら何もせず、今の revision を返す。
    /// 開始は映像のプロセスを起動し（止まっていれば）、テイクのフォルダを作って録画を求める。
    /// フォルダを作れないか、映像のプロセスが FAILED なら、STOPPED のまま結果を知らせる（コマンドは
    /// 受け付ける）。
    /// @param recording    録画するか
    /// @param media_folder メディアフォルダ（録音の設定のフォルダ）
    [[nodiscard]] CommandResult set_recording(bool recording, const std::string& media_folder);

    /// 映像のプロセスから録画の知らせが届いた。今の録画のものでなければ何もしない。
    void on_report(const video::VideoRecordingReport& report);

    /// 異常終了で閉じられなかった録画の復旧を求める。映像のプロセスが止まっていれば起動する。
    /// @param paths 録画のファイルの絶対パス。is_valid_recording_path() を満たさないものは捨てる
    void recover(const std::vector<std::string>& paths);

    /// 映像のプロセスから復旧の結果が届いた。通知を出す。
    void on_recovery(const video::VideoRecoveryReport& report);

    /// 映像のプロセスの状態が変わった。録画中か、閉じ終える前に、動いていた映像のプロセスが
    /// 止まったら（異常終了、ハング、FAILED）、録画を PROCESS_FAILED で止め、復旧を求める。
    /// 録画を始める前に FAILED になったら、PROCESS_FAILED で止めるだけにする（ファイルはない）。
    void on_process_state(control_protocol::VideoProcessState state);

    /// 今の状態を UI に送る（UI の接続時と、変わったとき）。
    void publish() const;

private:
    /// 録画を止めた状態にし、結果を記録して知らせる。
    void finish(control_protocol::VideoRecorderResult result);

    UiEventSink& ui_;
    VideoProcessControl& process_;
    control_protocol::VideoRecorder info_;
    /// 今か直前の録画のファイル。pa-video が閉じ終えたと知らせるまで open_ が true。
    std::string path_;
    bool open_ = false;
    /// 録画を始めてから、映像のプロセスが RUNNING になったのを見たか。起動中（STARTING）の知らせは
    /// 録画の失敗ではないが、動いた後の STARTING は異常終了からの起動し直しなので失敗にする。
    bool seen_running_ = false;
};

/// 映像のプロセスの録画の失敗の理由を、UI の結果に直す。
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] control_protocol::VideoRecorderResult video_recorder_result_of(
    video::RecordingFailure failure) noexcept;

}  // namespace vocroz::session
