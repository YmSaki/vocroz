// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のプロセス（pa-video）の起動を求めるポート（docs/adr/0046-video-architecture.md）。
// pa-video は映像を使わない本番で GPU とメモリを使わないよう、映像のプロセスを必要とする最初の
// コマンド（プレビューの購読、キャプチャの対象の一覧、録画や外部出力の開始、シーンを番組に出す
// 操作）を受けたときに起動する。session はその判断をし、起動、死活監視、再起動は pa-engine の
// VideoProcessSupervisor が行う。状態の変化は pa-engine が UI へ知らせ、UI の接続時の状態は
// session が映像の全体に続けて送る（state()）。
// 番組の状態（ソースと番組のシーン）とプレビューの購読も、このポートで pa-video へ伝える。
// 実装は最新の値を覚えておき、pa-video が起動し直したら送り直す（pa-video は状態を持たない）。
// 録画の開始、停止、復旧もこのポートで pa-video へ求める。録画のファイルを置くテイクのフォルダは
// 実装が作る（音声の録音の RecorderControl と同じく、ファイルシステムは pa-engine が扱う）。
// 外部出力の開始、停止、接続テストもこのポートで求める。結果は pa-video から外部出力の知らせ
// （VideoStreamReport）で届く。pa-video は開始の求め 1 つに必ず 1 つの終わりの知らせ（kStopped か
// kFailed）を、接続テストの求め 1 つに必ず 1 つの結果を返す。動いていた pa-video が止まったときと、
// FAILED になって求めを捨てたときだけは届かない。
#pragma once

#include <string>

#include "vocroz/common/result.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/video/program_state.h"
#include "vocroz/video/stream_output.h"

namespace vocroz::session {

/// 録画のファイル。
struct VideoRecordingTarget {
    /// テイクのフォルダの名前（メディアフォルダの中）。
    std::string take;
    /// 録画のファイルの絶対パス（UTF-8。テイクのフォルダの中の 01-Program.mp4）。pa-video からの
    /// 録画の知らせは、このパスで見分ける。
    std::string path;

    friend bool operator==(const VideoRecordingTarget&, const VideoRecordingTarget&) = default;
};

/// 映像のプロセスの起動の依頼。
/// スレッド安全性: コントロールスレッドから呼ぶ。実装はプロセスの起動を待たずに戻る。
class VideoProcessControl {
public:
    virtual ~VideoProcessControl() = default;

    /// 映像のプロセスが止まっていれば起動する。動いているか、起動中なら何もしない。
    /// 自動の再起動の上限を超えて FAILED になっていれば起動しない（restart() でだけ起動し直す）。
    virtual void ensure_started() = 0;

    /// FAILED か止まっている映像のプロセスを、自動の再起動の回数を数え直して起動し直す
    /// （オペレーターの restart_video_process の操作）。動いているか、起動中なら何もしない。
    virtual void restart() = 0;

    /// 今の映像のプロセスの状態。UI の接続時に送る。
    [[nodiscard]] virtual control_protocol::VideoProcessState state() const = 0;

    /// 番組の状態を伝える。動いていればすぐに送り、止まっていれば起動したときに送る。
    /// 起動はしない（起動の判断は ensure_started() の呼び出し側が行う）。
    /// @param state 番組の状態（全体）
    virtual void update_state(const video::VideoProgramState& state) = 0;

    /// プレビューを作らせるかを伝える。動いていればすぐに送り、起動したときにも送る。
    /// 起動はしない。
    virtual void set_preview_enabled(bool enabled) = 0;

    /// メディアフォルダの下にテイクのフォルダを作り、pa-video に録画を始めさせる。動いていれば
    /// すぐに求め、起動中なら接続したときに求める。起動はしない（呼び出し側が先に ensure_started()
    /// を呼ぶ）。結果は pa-video から録画の知らせ（VideoRecordingReport）で届く。
    /// @param media_folder メディアフォルダの絶対パス（UTF-8）。なければ作る
    /// @return 録画のファイル。フォルダを作れなければ FOLDER_UNAVAILABLE
    [[nodiscard]] virtual common::Result<VideoRecordingTarget,
                                         control_protocol::VideoRecorderResult>
    start_recording(const std::string& media_folder) = 0;

    /// pa-video に録画を止めさせる。接続を待っている開始の求めは取り消す。
    virtual void stop_recording() = 0;

    /// 異常終了で残った録画の復旧を pa-video に求める。動いていなければ、次に接続したときに求める
    /// （起動し直しをまたいで覚えておく）。起動はしない。結果は復旧の知らせ（VideoRecoveryReport）で
    /// 届く。
    /// @param path 録画のファイルの絶対パス（UTF-8）
    virtual void recover_recording(const std::string& path) = 0;

    /// pa-video に外部出力を始めさせる。動いていればすぐに求め、起動中なら接続したときに、ほかの
    /// 外部出力の求めと同じ順に求める（起動し直しをまたいで覚え、FAILED になったら捨てる）。
    /// 起動はしない（呼び出し側が先に ensure_started() を呼ぶ）。
    /// @param target 宛先（is_valid_stream_target() を満たす）。passphrase を含むので記録しない
    virtual void start_stream(const video::StreamTarget& target) = 0;

    /// pa-video に外部出力を止めさせる。起動中なら、覚えている開始の求めの後に送る（取り消さない。
    /// pa-video が開始の求めごとに終わりの知らせを返すため）。
    virtual void stop_stream() = 0;

    /// pa-video に外部出力の接続テストをさせる。送り方は start_stream() と同じ。起動はしない。
    /// @param target 宛先（is_valid_stream_target() を満たす）。passphrase を含むので記録しない
    virtual void test_stream(const video::StreamTarget& target) = 0;
};

}  // namespace vocroz::session
