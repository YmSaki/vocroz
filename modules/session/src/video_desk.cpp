// SPDX-License-Identifier: AGPL-3.0-only
//
// video_desk.h の実装。

#include "video_desk.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include "vocroz/session/entity_ids.h"
#include "vocroz/video/program_state.h"

#include "detail/revision_utils.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::ErrorCode;
using video::VideoEditError;

// --- DTO とドメインの値の変換 ---

video::VideoSourceKind to_domain(cp::VideoSourceKind kind) noexcept {
    switch (kind) {
        case cp::VideoSourceKind::kStillImage:
            return video::VideoSourceKind::kStillImage;
        case cp::VideoSourceKind::kWindow:
            return video::VideoSourceKind::kWindow;
        case cp::VideoSourceKind::kDisplay:
            return video::VideoSourceKind::kDisplay;
    }
    return video::VideoSourceKind::kStillImage;
}

cp::VideoSourceKind to_dto(video::VideoSourceKind kind) noexcept {
    switch (kind) {
        case video::VideoSourceKind::kStillImage:
            return cp::VideoSourceKind::kStillImage;
        case video::VideoSourceKind::kWindow:
            return cp::VideoSourceKind::kWindow;
        case video::VideoSourceKind::kDisplay:
            return cp::VideoSourceKind::kDisplay;
    }
    return cp::VideoSourceKind::kStillImage;
}

cp::VideoSourceStatus to_dto(video::VideoSourceStatus status) noexcept {
    switch (status) {
        case video::VideoSourceStatus::kPending:
            return cp::VideoSourceStatus::kPending;
        case video::VideoSourceStatus::kActive:
            return cp::VideoSourceStatus::kActive;
        case video::VideoSourceStatus::kLost:
            return cp::VideoSourceStatus::kLost;
        case video::VideoSourceStatus::kUnsupported:
            return cp::VideoSourceStatus::kUnsupported;
    }
    return cp::VideoSourceStatus::kLost;
}

video::VideoSource to_domain(const std::string& id, const cp::VideoSourceConfig& config) {
    video::VideoSource source;
    source.id = id;
    source.name = config.name;
    source.kind = to_domain(config.kind);
    source.still_image_path = config.path;
    source.window_executable = config.window_executable;
    source.window_title = config.window_title;
    source.display_device = config.display_device;
    source.capture_cursor = config.capture_cursor;
    return source;
}

cp::VideoSourceConfig to_dto(const video::VideoSource& source) {
    cp::VideoSourceConfig config;
    config.name = source.name;
    config.kind = to_dto(source.kind);
    config.path = source.still_image_path;
    config.window_executable = source.window_executable;
    config.window_title = source.window_title;
    config.display_device = source.display_device;
    config.capture_cursor = source.capture_cursor;
    return config;
}

video::LayerGeometry to_domain(const cp::VideoLayerGeometry& g) {
    return video::LayerGeometry{
        video::Rect{g.x, g.y, g.width, g.height},
        video::CropInsets{g.crop_left, g.crop_top, g.crop_right, g.crop_bottom},
        g.opacity,
    };
}

cp::VideoLayerGeometry to_dto(const video::LayerGeometry& g) {
    return cp::VideoLayerGeometry{g.rect.x,      g.rect.y,      g.rect.width,
                                  g.rect.height, g.crop.left,   g.crop.top,
                                  g.crop.right,  g.crop.bottom, g.opacity};
}

video::VideoScene to_domain(const std::string& id, const cp::VideoSceneConfig& config) {
    video::VideoScene scene;
    scene.id = id;
    scene.name = config.name;
    scene.layers.reserve(config.layers.size());
    for (const auto& layer : config.layers) {
        scene.layers.push_back(
            video::VideoLayer{layer.layer_id, layer.source_id, to_domain(layer.geometry)});
    }
    return scene;
}

cp::VideoSceneConfig to_dto(const video::VideoScene& scene) {
    cp::VideoSceneConfig config;
    config.name = scene.name;
    config.layers.reserve(scene.layers.size());
    for (const auto& layer : scene.layers) {
        config.layers.push_back(cp::VideoLayer{layer.id, layer.source_id, to_dto(layer.geometry)});
    }
    return config;
}

video::VideoCanvas to_domain(const cp::VideoCanvas& canvas) {
    return video::VideoCanvas{canvas.width, canvas.height, canvas.fps};
}

cp::VideoCanvas to_dto(const video::VideoCanvas& canvas) {
    return cp::VideoCanvas{canvas.width, canvas.height, canvas.fps};
}

// 編集の拒否の理由を UI のエラーコードにする。ないものは NOT_FOUND、それ以外（規則、上限、
// 番組に出ているシーンの削除）は「今の状態では適用できない」INVALID_STATE にまとめる。
ErrorCode to_error(VideoEditError error) noexcept {
    switch (error) {
        case VideoEditError::kNotFound:
            return ErrorCode::kNotFound;
        case VideoEditError::kInvalid:
        case VideoEditError::kTooMany:
        case VideoEditError::kOnProgram:
            return ErrorCode::kInvalidState;
    }
    return ErrorCode::kInvalidState;
}

}  // namespace

VideoDesk::VideoDesk(UiEventSink& ui, VideoProcessControl& process) : ui_(ui), process_(process) {}

std::optional<cp::Revision> VideoDesk::revision_of(const std::string& entity_id) const {
    if (entity_id == kVideoEntityId) {
        return revision_;
    }
    const auto it = revisions_.find(entity_id);
    if (it == revisions_.end()) {
        return std::nullopt;
    }
    return it->second;
}

cp::Revision VideoDesk::entity_revision(const std::string& id) const {
    const auto it = revisions_.find(id);
    return it == revisions_.end() ? 0 : it->second;
}

VideoDesk::CommandResult VideoDesk::add_source(const std::string& source_id,
                                               const cp::VideoSourceConfig& config) {
    auto change = production_.add_source(to_domain(source_id, config));
    if (!change) {
        return common::make_unexpected(to_error(change.error()));
    }
    publish_change(change.value(), true);
    return revision_;
}

VideoDesk::CommandResult VideoDesk::set_source(const std::string& source_id,
                                               const cp::VideoSourceConfig& config) {
    auto change = production_.set_source(to_domain(source_id, config));
    if (!change) {
        return common::make_unexpected(to_error(change.error()));
    }
    publish_change(change.value(), true);
    return entity_revision(source_id);
}

VideoDesk::CommandResult VideoDesk::remove_source(const std::string& source_id) {
    const auto revision = entity_revision(source_id);
    auto change = production_.remove_source(source_id);
    if (!change) {
        return common::make_unexpected(to_error(change.error()));
    }
    publish_change(change.value(), true);
    return revision;
}

VideoDesk::CommandResult VideoDesk::add_scene(const std::string& scene_id,
                                              const cp::VideoSceneConfig& config) {
    auto change = production_.add_scene(to_domain(scene_id, config));
    if (!change) {
        return common::make_unexpected(to_error(change.error()));
    }
    publish_change(change.value(), true);
    return revision_;
}

VideoDesk::CommandResult VideoDesk::set_scene(const std::string& scene_id,
                                              const cp::VideoSceneConfig& config) {
    auto change = production_.set_scene(to_domain(scene_id, config));
    if (!change) {
        return common::make_unexpected(to_error(change.error()));
    }
    publish_change(change.value(), true);
    return entity_revision(scene_id);
}

VideoDesk::CommandResult VideoDesk::remove_scene(const std::string& scene_id) {
    const auto revision = entity_revision(scene_id);
    auto change = production_.remove_scene(scene_id);
    if (!change) {
        return common::make_unexpected(to_error(change.error()));
    }
    publish_change(change.value(), true);
    return revision;
}

VideoDesk::CommandResult VideoDesk::set_program_scene(const std::optional<std::string>& scene_id) {
    auto change = production_.set_program_scene(scene_id);
    if (!change) {
        return common::make_unexpected(to_error(change.error()));
    }
    publish_change(change.value(), true);
    // 番組に出すシーンを描くのは映像のプロセスなので、ここで初めて起動する。黒い画面に戻すだけ
    // なら起動しない（映像を使わない本番で GPU とメモリを使わないため）。
    if (scene_id) {
        process_.ensure_started();
    }
    return revision_;
}

VideoDesk::CommandResult VideoDesk::set_canvas(const cp::VideoCanvas& canvas) {
    auto change = production_.set_canvas(to_domain(canvas));
    if (!change) {
        return common::make_unexpected(to_error(change.error()));
    }
    publish_change(change.value(), true);
    return revision_;
}

VideoDesk::CommandResult VideoDesk::set_preview(bool enabled) {
    process_.set_preview_enabled(enabled);
    // プレビューを作るのは映像のプロセスなので、購読したら起動する。やめるだけなら起動しない。
    if (enabled) {
        process_.ensure_started();
    }
    return revision_;
}

VideoDesk::CommandResult VideoDesk::restart_process() {
    // 状態の変化（STARTING、RUNNING）は pa-engine が video_process_updated で知らせる。
    process_.restart();
    return revision_;
}

void VideoDesk::set_layer_geometry(const cp::SetVideoLayerGeometry& command) {
    const video::VideoScene* scene = production_.find_layer_scene(command.entity_id);
    if (scene == nullptr) {
        return;
    }
    const std::string scene_id = scene->id;
    // SetGain と同じく、同じ送り元から届いた古い seq の値で戻さない。
    if (!geometry_order_[command.entity_id].admit(command.origin, command.seq)) {
        return;
    }
    auto change = production_.set_layer_geometry(command.entity_id, to_domain(command.geometry));
    if (!change) {
        return;
    }
    publish_change(change.value(), false);
    ui_.publish(cp::VideoLayerGeometryAck{command.entity_id, command.seq, entity_revision(scene_id),
                                          command.origin});
}

void VideoDesk::on_source_event(const std::string& source_id, video::SourceStatusEvent event) {
    const auto status = production_.apply_source_event(source_id, event);
    if (!status) {
        return;
    }
    publish_source(source_id);
    if (*status == video::VideoSourceStatus::kLost) {
        cp::Notice notice;
        notice.severity = cp::NoticeSeverity::kWarning;
        notice.code = "video_source_lost";
        const auto* entry = production_.find_source(source_id);
        notice.params.emplace("name", entry->source.name.empty() ? source_id : entry->source.name);
        ui_.publish(notice);
    }
}

void VideoDesk::on_process_restarted() {
    for (const auto& id : production_.reset_all_sources()) {
        publish_source(id);
    }
}

void VideoDesk::publish_change(const video::ProductionChange& change, bool bump) {
    for (const auto& id : change.removed_sources) {
        revisions_.erase(id);
        ui_.publish(cp::VideoSourceRemoved{id});
    }
    for (const auto& id : change.removed_scenes) {
        revisions_.erase(id);
        ui_.publish(cp::VideoSceneRemoved{id});
    }
    for (const auto* ids : {&change.sources, &change.scenes}) {
        for (const auto& id : *ids) {
            const auto [it, inserted] = revisions_.try_emplace(id, cp::Revision{1});
            if (!inserted && bump) {
                detail::bump_revision(it->second);
            }
        }
    }
    for (const auto& id : change.sources) {
        publish_source(id);
    }
    for (const auto& id : change.scenes) {
        publish_scene(id);
    }
    // 残っていないレイヤーの順序の判定は忘れる。同じ ID のレイヤーを作り直したときに、
    // 前のレイヤーの seq と比べないため。
    std::erase_if(geometry_order_, [this](const auto& entry) {
        return production_.find_layer_scene(entry.first) == nullptr;
    });
    if (change.production) {
        if (bump) {
            detail::bump_revision(revision_);
        }
        publish_video();
    }
    sync_process();
}

void VideoDesk::set_media_folder(const std::string& folder) {
    if (folder == media_folder_) {
        return;
    }
    media_folder_ = folder;
    sync_process();
}

void VideoDesk::sync_process() {
    // 番組の状態は丸ごと送る。ドラッグでも送るのは、番組に出ているシーンの編集はそのまま番組に
    // 出るため（pa-video は次の合成の周期から新しい配置で描く）。
    process_.update_state(video::make_program_state(production_.snapshot(), media_folder_));
}

void VideoDesk::publish_video() const {
    cp::VideoInfo info;
    info.entity_id = kVideoEntityId;
    info.revision = revision_;
    info.canvas = to_dto(production_.canvas());
    info.program_scene_id = production_.program_scene_id();
    for (const auto& entry : production_.sources()) {
        info.source_ids.push_back(entry.source.id);
    }
    for (const auto& scene : production_.scenes()) {
        info.scene_ids.push_back(scene.id);
    }
    ui_.publish(cp::VideoUpdated{std::move(info)});
}

void VideoDesk::publish_source(const std::string& source_id) const {
    const auto* entry = production_.find_source(source_id);
    if (entry == nullptr) {
        return;
    }
    ui_.publish(cp::VideoSourceUpdated{cp::VideoSource{
        source_id, entity_revision(source_id), to_dto(entry->source), to_dto(entry->status)}});
}

void VideoDesk::publish_scene(const std::string& scene_id) const {
    const auto* scene = production_.find_scene(scene_id);
    if (scene == nullptr) {
        return;
    }
    ui_.publish(
        cp::VideoSceneUpdated{cp::VideoScene{scene_id, entity_revision(scene_id), to_dto(*scene)}});
}

void VideoDesk::publish_all() const {
    publish_video();
    for (const auto& entry : production_.sources()) {
        publish_source(entry.source.id);
    }
    for (const auto& scene : production_.scenes()) {
        publish_scene(scene.id);
    }
    // 状態の変化は pa-engine が知らせるので、接続した UI には今の状態だけをここで送る。
    ui_.publish(cp::VideoProcessUpdated{process_.state()});
}

bool VideoDesk::restore(const SavedVideo& saved) {
    video::ProductionSnapshot snapshot;
    snapshot.canvas = to_domain(saved.canvas);
    for (const auto& source : saved.sources) {
        snapshot.sources.push_back(to_domain(source.id, source.config));
    }
    for (const auto& scene : saved.scenes) {
        snapshot.scenes.push_back(to_domain(scene.id, scene.config));
    }
    snapshot.program_scene_id = saved.program_scene_id;
    const bool dropped = production_.restore(snapshot);
    revisions_.clear();
    geometry_order_.clear();
    for (const auto& entry : production_.sources()) {
        revisions_.emplace(entry.source.id, cp::Revision{1});
    }
    for (const auto& scene : production_.scenes()) {
        revisions_.emplace(scene.id, cp::Revision{1});
    }
    // 起動した映像のプロセスに、戻した番組を描かせる。
    sync_process();
    return dropped;
}

SavedVideo VideoDesk::saved() const {
    const auto snapshot = production_.snapshot();
    SavedVideo saved;
    saved.canvas = to_dto(snapshot.canvas);
    std::transform(snapshot.sources.begin(), snapshot.sources.end(),
                   std::back_inserter(saved.sources), [](const video::VideoSource& source) {
                       return SavedVideoSource{source.id, to_dto(source)};
                   });
    std::transform(
        snapshot.scenes.begin(), snapshot.scenes.end(), std::back_inserter(saved.scenes),
        [](const video::VideoScene& scene) { return SavedVideoScene{scene.id, to_dto(scene)}; });
    saved.program_scene_id = snapshot.program_scene_id;
    return saved;
}

}  // namespace vocroz::session
