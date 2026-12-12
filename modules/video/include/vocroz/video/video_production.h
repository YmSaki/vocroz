// SPDX-License-Identifier: AGPL-3.0-only
//
// 映像の番組の状態（キャンバス、ソース、シーン、番組に出ているシーン）と、その編集の規則。
//
// 番組に出ていないシーンの編集が、ルーティングのステージングにあたる。番組のシーンの切り替え
// （set_program_scene）で、編集の済んだシーンを一度に番組へ出す（スタジオモード。
// docs/adr/0026-routing-staging.md のステージングと適用と同じ考え方）。番組に出ているシーンの
// 編集は、そのまま番組に出る。
//
// 編集は検証してから丸ごと反映し、問題があれば何も変えない。番組に出ているシーンは削除できない
// （番組が暗黙に黒くならないよう、先に別のシーンに切り替える）。ソースを削除したら、それを描く
// レイヤーをすべてのシーンから取り除く。
//
// revision はここでは持たず、どの entity が変わったか（ProductionChange）を返す。revision を
// 進めるかどうか（離散の操作か、ドラッグのような連続値か、観測値か）は、コマンドを適用する
// session が決める。
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "vocroz/common/result.h"
#include "vocroz/video/source_status.h"
#include "vocroz/video/video_canvas.h"
#include "vocroz/video/video_layer.h"
#include "vocroz/video/video_scene.h"
#include "vocroz/video/video_source.h"

namespace vocroz::video {

/// 編集を受け付けなかった理由。
enum class VideoEditError {
    kNotFound,  ///< 対象のソース、シーン、レイヤーがない
    kInvalid,  ///< 値が規則に合わない（ID の形式、重複、範囲、参照先のないレイヤーなど）
    kTooMany,  ///< ソース、シーン、レイヤーの数が上限を超える
    kOnProgram,  ///< 番組に出ているシーンは削除できない
};

/// 取り込みの状態を付けたソース。
struct SourceEntry {
    VideoSource source;
    VideoSourceStatus status = VideoSourceStatus::kPending;

    friend bool operator==(const SourceEntry&, const SourceEntry&) = default;
};

/// 1 回の編集で変わった entity。
struct ProductionChange {
    /// キャンバス、番組のシーン、ソースとシーンの一覧（追加、削除）のどれかが変わった。
    bool production = false;
    /// 追加したか中身が変わったソースの ID。
    std::vector<std::string> sources;
    /// 削除したソースの ID。
    std::vector<std::string> removed_sources;
    /// 追加したか中身が変わったシーンの ID。
    std::vector<std::string> scenes;
    /// 削除したシーンの ID。
    std::vector<std::string> removed_scenes;

    /// 何も変わらなかったら true。
    [[nodiscard]] bool empty() const noexcept {
        return !production && sources.empty() && removed_sources.empty() && scenes.empty() &&
               removed_scenes.empty();
    }

    friend bool operator==(const ProductionChange&, const ProductionChange&) = default;
};

/// 保存と復元に使う、番組の状態のうち保存する値。取り込みの状態は保存しない（観測値で、
/// 起動し直したら pa-video が探し直す）。
struct ProductionSnapshot {
    VideoCanvas canvas;
    std::vector<VideoSource> sources;
    std::vector<VideoScene> scenes;
    /// 番組に出ているシーン。std::nullopt は黒い画面。
    std::optional<std::string> program_scene_id;

    friend bool operator==(const ProductionSnapshot&, const ProductionSnapshot&) = default;
};

/// 映像の番組の状態と編集の規則。
/// 初期状態は既定のキャンバス、ソースとシーンなし、番組は黒い画面。
/// スレッド安全性: 1 つのスレッド（pa-engine のコントロールスレッド）からだけ使う。
class VideoProduction {
public:
    using EditResult = common::Result<ProductionChange, VideoEditError>;

    /// キャンバス。
    [[nodiscard]] const VideoCanvas& canvas() const noexcept {
        return canvas_;
    }
    /// 番組に出ているシーンの ID。std::nullopt は黒い画面。
    [[nodiscard]] const std::optional<std::string>& program_scene_id() const noexcept {
        return program_scene_id_;
    }
    /// ソース（追加した順）。
    [[nodiscard]] const std::vector<SourceEntry>& sources() const noexcept {
        return sources_;
    }
    /// シーン（追加した順）。
    [[nodiscard]] const std::vector<VideoScene>& scenes() const noexcept {
        return scenes_;
    }

    /// ソースを探す。なければ nullptr。
    [[nodiscard]] const SourceEntry* find_source(const std::string& id) const noexcept;
    /// シーンを探す。なければ nullptr。
    [[nodiscard]] const VideoScene* find_scene(const std::string& id) const noexcept;
    /// レイヤーを含むシーンを探す。なければ nullptr。
    [[nodiscard]] const VideoScene* find_layer_scene(const std::string& layer_id) const noexcept;

    /// ソースを足す。状態は PENDING から始める。
    /// @return ID が使われているか規則に合わなければ kInvalid、上限なら kTooMany
    [[nodiscard]] EditResult add_source(VideoSource source);

    /// ソースの名前と対象を置き換える。対象が変わったら PENDING に戻し、探し直させる。
    /// @return ソースがなければ kNotFound、規則に合わなければ kInvalid
    [[nodiscard]] EditResult set_source(VideoSource source);

    /// ソースを削除し、それを描くレイヤーをすべてのシーンから取り除く。
    /// @return ソースがなければ kNotFound
    [[nodiscard]] EditResult remove_source(const std::string& id);

    /// シーンを足す。
    /// @return ID が使われているか規則に合わなければ kInvalid、上限なら kTooMany
    [[nodiscard]] EditResult add_scene(VideoScene scene);

    /// シーンの名前とレイヤー（追加、削除、Z-order、配置）を丸ごと置き換える。
    /// @return シーンがなければ kNotFound、規則に合わなければ kInvalid、レイヤーが上限を超えれば
    ///         kTooMany
    [[nodiscard]] EditResult set_scene(VideoScene scene);

    /// シーンを削除する。
    /// @return シーンがなければ kNotFound、番組に出ていれば kOnProgram
    [[nodiscard]] EditResult remove_scene(const std::string& id);

    /// 番組に出すシーンを切り替える。
    /// @param scene_id シーンの ID。std::nullopt は黒い画面
    /// @return シーンがなければ kNotFound
    [[nodiscard]] EditResult set_program_scene(const std::optional<std::string>& scene_id);

    /// キャンバスを変える。
    /// @return 選べない組み合わせなら kInvalid
    [[nodiscard]] EditResult set_canvas(const VideoCanvas& canvas);

    /// レイヤーの配置だけを変える（ドラッグ）。
    /// @return レイヤーがなければ kNotFound、配置が規則に合わなければ kInvalid
    [[nodiscard]] EditResult set_layer_geometry(const std::string& layer_id,
                                                const LayerGeometry& geometry);

    /// ソースの取り込みの状態を進める。
    /// @return 変わったら新しい状態。ソースがないか、受け付けないイベントなら std::nullopt
    std::optional<VideoSourceStatus> apply_source_event(const std::string& id,
                                                        SourceStatusEvent event);

    /// すべてのソースを探し直させる（pa-video が起動し直したとき）。
    /// @return 状態が変わったソースの ID
    std::vector<std::string> reset_all_sources();

    /// 保存する値を返す。
    [[nodiscard]] ProductionSnapshot snapshot() const;

    /// 保存した値から戻す。規則に合わないソースとシーン（壊れた設定、上限を下げた古い設定）は
    /// 1 つずつ捨て、残りを戻す。番組のシーンが残らなければ黒い画面にする。キャンバスが選べない
    /// 組み合わせなら既定に戻す。ソースはすべて PENDING から始める。
    /// @return 捨てたソースとシーンがあれば true
    bool restore(const ProductionSnapshot& saved);

private:
    [[nodiscard]] SourceEntry* find_source_entry(const std::string& id) noexcept;
    [[nodiscard]] VideoScene* find_scene_entry(const std::string& id) noexcept;
    [[nodiscard]] bool layer_id_used_elsewhere(const std::string& layer_id,
                                               const std::string& scene_id) const;
    [[nodiscard]] common::Result<void, VideoEditError> check_scene(const VideoScene& scene) const;

    VideoCanvas canvas_;
    std::vector<SourceEntry> sources_;
    std::vector<VideoScene> scenes_;
    std::optional<std::string> program_scene_id_;
};

}  // namespace vocroz::video
