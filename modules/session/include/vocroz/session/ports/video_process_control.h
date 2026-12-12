// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像のプロセス（pa-video）の起動を求めるポート（docs/adr/0046-video-architecture.md）。
// pa-video は映像を使わない本番で GPU とメモリを使わないよう、映像のプロセスを必要とする最初の
// コマンド（プレビューの購読、キャプチャの対象の一覧、録画や外部出力の開始、シーンを番組に出す
// 操作）を受けたときに起動する。session はその判断をし、起動、死活監視、再起動は pa-engine の
// VideoProcessSupervisor が行う。状態の変化は pa-engine が UI へ知らせ、UI の接続時の状態は
// session が映像の全体に続けて送る（state()）。
// pa-video へ送るシーンとソースの状態は、それを持つ WP で足す。
#pragma once

#include "vocroz/control_protocol/states.h"

namespace vocroz::session {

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
};

}  // namespace vocroz::session
