// SPDX-License-Identifier: AGPL-3.0-only
//
// video_production.h の実装。

#include "vocroz/video/video_production.h"

#include <algorithm>
#include <iterator>
#include <set>
#include <utility>

#include "vocroz/video/constants.h"

#include "production_rules.h"

namespace vocroz::video {
namespace {

using common::make_unexpected;

// 静止画にはマウスカーソルがないので、送られてきた値によらず含めない形にそろえる。
VideoSource normalized(VideoSource source) {
    if (source.kind == VideoSourceKind::kStillImage) {
        source.capture_cursor = false;
    }
    return source;
}

// 取り込む対象（種類と識別子）が同じなら true。名前やカーソルの有無だけの変更では探し直さない。
bool same_target(const VideoSource& a, const VideoSource& b) noexcept {
    return a.kind == b.kind && a.still_image_path == b.still_image_path &&
           a.window_executable == b.window_executable && a.window_title == b.window_title &&
           a.display_device == b.display_device;
}

}  // namespace

const SourceEntry* VideoProduction::find_source(const std::string& id) const noexcept {
    const auto it = std::find_if(sources_.begin(), sources_.end(),
                                 [&id](const SourceEntry& e) { return e.source.id == id; });
    return it == sources_.end() ? nullptr : &*it;
}

SourceEntry* VideoProduction::find_source_entry(const std::string& id) noexcept {
    return const_cast<SourceEntry*>(std::as_const(*this).find_source(id));
}

const VideoScene* VideoProduction::find_scene(const std::string& id) const noexcept {
    const auto it = std::find_if(scenes_.begin(), scenes_.end(),
                                 [&id](const VideoScene& s) { return s.id == id; });
    return it == scenes_.end() ? nullptr : &*it;
}

VideoScene* VideoProduction::find_scene_entry(const std::string& id) noexcept {
    return const_cast<VideoScene*>(std::as_const(*this).find_scene(id));
}

const VideoScene* VideoProduction::find_layer_scene(const std::string& layer_id) const noexcept {
    for (const auto& scene : scenes_) {
        for (const auto& layer : scene.layers) {
            if (layer.id == layer_id) {
                return &scene;
            }
        }
    }
    return nullptr;
}

bool VideoProduction::layer_id_used_elsewhere(const std::string& layer_id,
                                              const std::string& scene_id) const {
    const VideoScene* owner = find_layer_scene(layer_id);
    return owner != nullptr && owner->id != scene_id;
}

// シーンの値と、ほかのシーンやソースとの関係を確かめる。レイヤーの ID はすべてのシーンを通して
// 一意にする。ドラッグ（set_layer_geometry）をレイヤーの ID だけで指せるようにするため。
common::Result<void, VideoEditError> VideoProduction::check_scene(const VideoScene& scene) const {
    if (!is_valid_id(scene.id, kVideoSceneIdPrefix) || !is_valid_name(scene.name)) {
        return make_unexpected(VideoEditError::kInvalid);
    }
    if (scene.layers.size() > kMaxVideoLayersPerScene) {
        return make_unexpected(VideoEditError::kTooMany);
    }
    std::set<std::string> layer_ids;
    for (const auto& layer : scene.layers) {
        if (!is_valid_id(layer.id, kVideoLayerIdPrefix) || !layer_ids.insert(layer.id).second ||
            layer_id_used_elsewhere(layer.id, scene.id) ||
            find_source(layer.source_id) == nullptr || !is_valid_geometry(layer.geometry)) {
            return make_unexpected(VideoEditError::kInvalid);
        }
    }
    return {};
}

VideoProduction::EditResult VideoProduction::add_source(VideoSource source) {
    if (!is_valid_source(source) || find_source(source.id) != nullptr) {
        return make_unexpected(VideoEditError::kInvalid);
    }
    if (sources_.size() >= kMaxVideoSources) {
        return make_unexpected(VideoEditError::kTooMany);
    }
    ProductionChange change;
    change.production = true;
    change.sources.push_back(source.id);
    sources_.push_back(SourceEntry{normalized(std::move(source)), VideoSourceStatus::kPending});
    return change;
}

VideoProduction::EditResult VideoProduction::set_source(VideoSource source) {
    SourceEntry* entry = find_source_entry(source.id);
    if (entry == nullptr) {
        return make_unexpected(VideoEditError::kNotFound);
    }
    if (!is_valid_source(source)) {
        return make_unexpected(VideoEditError::kInvalid);
    }
    source = normalized(std::move(source));
    ProductionChange change;
    if (entry->source == source) {
        return change;
    }
    if (!same_target(entry->source, source)) {
        // 別の対象を選び直したら、前の対象での状態（LOST など）は当てはまらないので探し直す。
        entry->status = VideoSourceStatus::kPending;
    }
    entry->source = std::move(source);
    change.sources.push_back(entry->source.id);
    return change;
}

VideoProduction::EditResult VideoProduction::remove_source(const std::string& id) {
    const auto it = std::find_if(sources_.begin(), sources_.end(),
                                 [&id](const SourceEntry& e) { return e.source.id == id; });
    if (it == sources_.end()) {
        return make_unexpected(VideoEditError::kNotFound);
    }
    sources_.erase(it);
    ProductionChange change;
    change.production = true;
    change.removed_sources.push_back(id);
    // 削除したソースを描くレイヤーを残すと、参照先のないレイヤーができる。
    for (auto& scene : scenes_) {
        const auto removed = std::erase_if(
            scene.layers, [&id](const VideoLayer& layer) { return layer.source_id == id; });
        if (removed > 0) {
            change.scenes.push_back(scene.id);
        }
    }
    return change;
}

VideoProduction::EditResult VideoProduction::add_scene(VideoScene scene) {
    if (find_scene(scene.id) != nullptr) {
        return make_unexpected(VideoEditError::kInvalid);
    }
    if (auto checked = check_scene(scene); !checked) {
        return make_unexpected(checked.error());
    }
    if (scenes_.size() >= kMaxVideoScenes) {
        return make_unexpected(VideoEditError::kTooMany);
    }
    ProductionChange change;
    change.production = true;
    change.scenes.push_back(scene.id);
    scenes_.push_back(std::move(scene));
    return change;
}

VideoProduction::EditResult VideoProduction::set_scene(VideoScene scene) {
    VideoScene* current = find_scene_entry(scene.id);
    if (current == nullptr) {
        return make_unexpected(VideoEditError::kNotFound);
    }
    if (auto checked = check_scene(scene); !checked) {
        return make_unexpected(checked.error());
    }
    ProductionChange change;
    if (*current == scene) {
        return change;
    }
    *current = std::move(scene);
    change.scenes.push_back(current->id);
    return change;
}

VideoProduction::EditResult VideoProduction::remove_scene(const std::string& id) {
    const auto it = std::find_if(scenes_.begin(), scenes_.end(),
                                 [&id](const VideoScene& s) { return s.id == id; });
    if (it == scenes_.end()) {
        return make_unexpected(VideoEditError::kNotFound);
    }
    if (program_scene_id_ == id) {
        return make_unexpected(VideoEditError::kOnProgram);
    }
    scenes_.erase(it);
    ProductionChange change;
    change.production = true;
    change.removed_scenes.push_back(id);
    return change;
}

VideoProduction::EditResult VideoProduction::set_program_scene(
    const std::optional<std::string>& scene_id) {
    if (scene_id && find_scene(*scene_id) == nullptr) {
        return make_unexpected(VideoEditError::kNotFound);
    }
    ProductionChange change;
    if (program_scene_id_ != scene_id) {
        program_scene_id_ = scene_id;
        change.production = true;
    }
    return change;
}

VideoProduction::EditResult VideoProduction::set_canvas(const VideoCanvas& canvas) {
    if (!is_supported_canvas(canvas)) {
        return make_unexpected(VideoEditError::kInvalid);
    }
    ProductionChange change;
    if (canvas_ != canvas) {
        canvas_ = canvas;
        change.production = true;
    }
    return change;
}

VideoProduction::EditResult VideoProduction::set_layer_geometry(const std::string& layer_id,
                                                                const LayerGeometry& geometry) {
    VideoScene* scene = const_cast<VideoScene*>(find_layer_scene(layer_id));
    if (scene == nullptr) {
        return make_unexpected(VideoEditError::kNotFound);
    }
    if (!is_valid_geometry(geometry)) {
        return make_unexpected(VideoEditError::kInvalid);
    }
    ProductionChange change;
    for (auto& layer : scene->layers) {
        if (layer.id == layer_id && layer.geometry != geometry) {
            layer.geometry = geometry;
            change.scenes.push_back(scene->id);
        }
    }
    return change;
}

std::optional<VideoSourceStatus> VideoProduction::apply_source_event(const std::string& id,
                                                                     SourceStatusEvent event) {
    SourceEntry* entry = find_source_entry(id);
    if (entry == nullptr) {
        return std::nullopt;
    }
    const auto next = next_source_status(entry->status, event);
    if (!next || *next == entry->status) {
        return std::nullopt;
    }
    entry->status = *next;
    return next;
}

std::vector<std::string> VideoProduction::reset_all_sources() {
    std::vector<std::string> changed;
    for (const auto& entry : sources_) {
        if (apply_source_event(entry.source.id, SourceStatusEvent::kReset)) {
            changed.push_back(entry.source.id);
        }
    }
    return changed;
}

ProductionSnapshot VideoProduction::snapshot() const {
    ProductionSnapshot saved;
    saved.canvas = canvas_;
    saved.sources.reserve(sources_.size());
    std::transform(sources_.begin(), sources_.end(), std::back_inserter(saved.sources),
                   [](const SourceEntry& e) { return e.source; });
    saved.scenes = scenes_;
    saved.program_scene_id = program_scene_id_;
    return saved;
}

bool VideoProduction::restore(const ProductionSnapshot& saved) {
    *this = VideoProduction{};
    bool dropped = false;
    if (!set_canvas(saved.canvas)) {
        dropped = true;
    }
    for (const auto& source : saved.sources) {
        if (!add_source(source)) {
            dropped = true;
        }
    }
    for (const auto& scene : saved.scenes) {
        if (!add_scene(scene)) {
            dropped = true;
        }
    }
    if (saved.program_scene_id && !set_program_scene(saved.program_scene_id)) {
        // 番組のシーンが戻らなければ黒い画面にする。ほかのシーンを勝手に番組に出さない。
        dropped = true;
    }
    return dropped;
}

}  // namespace vocroz::video
