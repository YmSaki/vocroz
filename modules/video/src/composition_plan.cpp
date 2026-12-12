// SPDX-License-Identifier: AGPL-3.0-only
//
// composition_plan.h の実装。

#include "vocroz/video/composition_plan.h"

#include <algorithm>
#include <optional>

namespace vocroz::video {
namespace {

const SourceFrameInfo* find_frame(std::span<const SourceFrameInfo> frames,
                                  const std::string& source_id) noexcept {
    const auto it = std::find_if(frames.begin(), frames.end(), [&source_id](const auto& frame) {
        return frame.source_id == source_id;
    });
    return it == frames.end() ? nullptr : &*it;
}

// 1 つの軸の、描く範囲と読む範囲。
struct Span1d {
    double dest_begin;
    double dest_end;
    double source_begin;
    double source_length;
};

// 描く範囲 [dest, dest + dest_length) をキャンバス [0, canvas) に切り詰め、読む範囲
// [source, source + source_length) を同じ割合で縮める。何も残らなければ std::nullopt。
std::optional<Span1d> clip_axis(double dest, double dest_length, double canvas, double source,
                                double source_length) noexcept {
    const double begin = std::max(dest, 0.0);
    const double end = std::min(dest + dest_length, canvas);
    if (end <= begin) {
        return std::nullopt;
    }
    const double scale = source_length / dest_length;
    return Span1d{begin, end, source + (begin - dest) * scale, (end - begin) * scale};
}

}  // namespace

std::vector<LayerPlacement> plan_composition(const VideoScene& scene, const VideoCanvas& canvas,
                                             std::span<const SourceFrameInfo> frames) {
    std::vector<LayerPlacement> placements;
    placements.reserve(scene.layers.size());
    const auto canvas_width = static_cast<double>(canvas.width);
    const auto canvas_height = static_cast<double>(canvas.height);
    for (const auto& layer : scene.layers) {
        const SourceFrameInfo* frame = find_frame(frames, layer.source_id);
        const LayerGeometry& g = layer.geometry;
        if (frame == nullptr || frame->size.width == 0 || frame->size.height == 0 ||
            g.opacity <= 0.0) {
            continue;
        }
        const auto frame_width = static_cast<double>(frame->size.width);
        const auto frame_height = static_cast<double>(frame->size.height);
        const double crop_width = frame_width * (1.0 - g.crop.left - g.crop.right);
        const double crop_height = frame_height * (1.0 - g.crop.top - g.crop.bottom);
        if (crop_width <= 0.0 || crop_height <= 0.0) {
            continue;
        }
        const auto x = clip_axis(g.rect.x * canvas_width, g.rect.width * canvas_width, canvas_width,
                                 g.crop.left * frame_width, crop_width);
        const auto y = clip_axis(g.rect.y * canvas_height, g.rect.height * canvas_height,
                                 canvas_height, g.crop.top * frame_height, crop_height);
        if (!x || !y) {
            continue;
        }
        placements.push_back(LayerPlacement{
            layer.id,
            layer.source_id,
            Rect{x->source_begin, y->source_begin, x->source_length, y->source_length},
            Rect{x->dest_begin, y->dest_begin, x->dest_end - x->dest_begin,
                 y->dest_end - y->dest_begin},
            std::min(g.opacity, 1.0),
        });
    }
    return placements;
}

}  // namespace vocroz::video
