// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の番組（キャンバス、ソース、シーン、番組のシーン）へのコマンドの適用と revision
// （docs/adr/0046-video-architecture.md）。
// 編集の規則は video のドメイン（video::VideoProduction）が持ち、ここは control-protocol の DTO
// との変換、entity ごとの revision、UI への通知、保存する値の受け渡しだけを行う。
//
// revision の進め方は ADR-0026 のルーティングと ADR-0015 の観測値の規則にそろえる。
// - 離散の操作（ソースとシーンの追加、変更、削除、番組のシーンの切り替え、キャンバス）は進める
// - レイヤーの配置のドラッグは seq の後勝ちにして進めない（ドラッグ中のシーンの編集を
//   REVISION_CONFLICT で弾かないため）
// - ソースの取り込みの状態（LOST など）は観測値なので進めない
//
// 番組にシーンを出したら、映像のプロセス（pa-video）の起動を依頼する。映像を使わない本番で
// GPU とメモリを使わないよう、映像のプロセスを必要とする最初のコマンドまで起動しないため。
#pragma once

#include <map>
#include <optional>
#include <string>

#include "vocroz/common/result.h"
#include "vocroz/control_protocol/commands.h"
#include "vocroz/control_protocol/entities.h"
#include "vocroz/control_protocol/states.h"
#include "vocroz/control_protocol/video_entities.h"
#include "vocroz/session/ports/ui_event_sink.h"
#include "vocroz/session/ports/video_process_control.h"
#include "vocroz/session/settings.h"
#include "vocroz/video/source_status.h"
#include "vocroz/video/video_production.h"

#include "gain_sequence_gate.h"

namespace vocroz::session {

/// 映像の番組の状態とコマンドの適用。
/// スレッド安全性: コントロールスレッドからだけ使う。
class VideoDesk {
public:
    /// コマンドの結果。適用した後の revision か、拒否の理由。
    using CommandResult = common::Result<control_protocol::Revision, control_protocol::ErrorCode>;

    /// @param ui      通知の送り先。このオブジェクトより長く生存させる
    /// @param process 映像のプロセスの起動の依頼先。このオブジェクトより長く生存させる
    VideoDesk(UiEventSink& ui, VideoProcessControl& process);

    /// entity（"video"、ソース、シーン）の今の revision。映像の entity でなければ std::nullopt。
    [[nodiscard]] std::optional<control_protocol::Revision> revision_of(
        const std::string& entity_id) const;

    /// 映像の番組の状態（保存した値から戻したもの、コマンドで変えたもの）。
    [[nodiscard]] const video::VideoProduction& production() const noexcept {
        return production_;
    }

    // --- 離散コマンド。どれも規則に合わなければ INVALID_STATE、対象がなければ NOT_FOUND ---

    /// ソースを足す（対象は "video"）。
    [[nodiscard]] CommandResult add_source(const std::string& source_id,
                                           const control_protocol::VideoSourceConfig& config);
    /// ソースの名前と対象を置き換える（対象はソース）。
    [[nodiscard]] CommandResult set_source(const std::string& source_id,
                                           const control_protocol::VideoSourceConfig& config);
    /// ソースを削除し、それを描くレイヤーをすべてのシーンから取り除く（対象はソース）。
    /// @return 削除したソースの最後の revision
    [[nodiscard]] CommandResult remove_source(const std::string& source_id);
    /// シーンを足す（対象は "video"）。
    [[nodiscard]] CommandResult add_scene(const std::string& scene_id,
                                          const control_protocol::VideoSceneConfig& config);
    /// シーンの名前とレイヤーを置き換える（対象はシーン）。
    [[nodiscard]] CommandResult set_scene(const std::string& scene_id,
                                          const control_protocol::VideoSceneConfig& config);
    /// シーンを削除する（対象はシーン）。番組に出ていれば INVALID_STATE。
    /// @return 削除したシーンの最後の revision
    [[nodiscard]] CommandResult remove_scene(const std::string& scene_id);
    /// 番組に出すシーンを切り替える（対象は "video"）。std::nullopt は黒い画面。
    /// シーンを出したら、映像のプロセスが止まっていれば起動を依頼する。
    [[nodiscard]] CommandResult set_program_scene(const std::optional<std::string>& scene_id);
    /// キャンバスを変える（対象は "video"）。
    [[nodiscard]] CommandResult set_canvas(const control_protocol::VideoCanvas& canvas);
    /// プレビューを購読するか、やめる（対象は "video"）。revision は進めない。購読したら、
    /// 映像のプロセスが止まっていれば起動を依頼する。
    [[nodiscard]] CommandResult set_preview(bool enabled);
    /// 映像のプロセスを、自動の再起動の回数を数え直して起動し直す（対象は "video"）。オペレーターが
    /// FAILED から戻す操作。revision は進めない。
    [[nodiscard]] CommandResult restart_process();

    /// レイヤーの配置のドラッグを適用し、VideoLayerGeometryAck を返す。同じ送り元の古い seq、
    /// ないレイヤー、規則に合わない配置は、何も返さずに捨てる（SetGain と同じ扱い）。
    void set_layer_geometry(const control_protocol::SetVideoLayerGeometry& command);

    /// 映像のプロセスからの、ソースの取り込みの状態の通知を反映する。変わったらソースを送り、
    /// 失われたら通知（video_source_lost）を出す。ほかの対象へは切り替えない。
    /// @param source_id ソースの ID。削除済みのソースなら何もしない
    /// @param event     通知
    void on_source_event(const std::string& source_id, video::SourceStatusEvent event);

    /// 映像のプロセスが起動し直した。すべてのソースを PENDING に戻して探し直させる。
    void on_process_restarted();

    /// 映像の全体、ソース、シーン、映像のプロセスの状態を順に送る。UI の接続時に、
    /// スナップショットの後で送る。
    void publish_all() const;

    /// 保存した値から戻す。規則に合わないソースとシーンは捨てる。revision はすべて 1 から始める。
    /// 起動時に 1 回だけ呼ぶ。
    /// @return 捨てたものがあれば true
    bool restore(const SavedVideo& saved);

    /// 保存する値。
    [[nodiscard]] SavedVideo saved() const;

    /// メディアフォルダ（録音の設定のフォルダ）を伝える。静止画のソースはこのフォルダからの
    /// 相対パスなので、変わったら映像のプロセスへ番組の状態を送り直し、静止画を読み直させる。
    /// UI の状態（revision）は変えない。
    /// @param folder メディアフォルダの絶対パス（UTF-8）
    void set_media_folder(const std::string& folder);

private:
    /// 変わった entity の revision を進め（bump が true のとき）、UI と映像のプロセスに送る。
    void publish_change(const video::ProductionChange& change, bool bump);
    /// 映像のプロセスへ番組の状態を伝える。
    void sync_process();
    void publish_video() const;
    void publish_source(const std::string& source_id) const;
    void publish_scene(const std::string& scene_id) const;
    [[nodiscard]] control_protocol::Revision entity_revision(const std::string& id) const;

    UiEventSink& ui_;
    VideoProcessControl& process_;
    video::VideoProduction production_;
    control_protocol::Revision revision_ = 1;
    /// ソースとシーンの revision（ID ごと）。
    std::map<std::string, control_protocol::Revision> revisions_;
    /// レイヤーの配置のドラッグの順序の判定（レイヤーの ID ごと）。
    std::map<std::string, GainSequenceGate> geometry_order_;
    /// 映像のプロセスへ送るメディアフォルダ。
    std::string media_folder_;
};

}  // namespace vocroz::session
