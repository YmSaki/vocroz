// SPDX-License-Identifier: AGPL-3.0-only
//
// program_state.h の実装。

#include "vocroz/video/program_state.h"

#include <algorithm>
#include <utility>

namespace vocroz::video {

VideoProgramState make_program_state(const ProductionSnapshot& snapshot, std::string media_folder) {
    VideoProgramState state;
    state.canvas = snapshot.canvas;
    state.media_folder = std::move(media_folder);
    state.sources.reserve(snapshot.sources.size());
    for (const auto& source : snapshot.sources) {
        auto copy = source;
        copy.name.clear();
        state.sources.push_back(std::move(copy));
    }
    if (snapshot.program_scene_id) {
        const auto it = std::find_if(
            snapshot.scenes.begin(), snapshot.scenes.end(),
            [&](const VideoScene& scene) { return scene.id == *snapshot.program_scene_id; });
        if (it != snapshot.scenes.end()) {
            state.program = *it;
            state.program->name.clear();
        }
    }
    return state;
}

}  // namespace vocroz::video
