// SPDX-License-Identifier: AGPL-3.0-only
//
// source_status.h の実装。遷移の規則は状態機械（src/state/）の遷移表にある。

#include "vocroz/video/source_status.h"

#include "state/source_state_machine.h"

namespace vocroz::video {

std::optional<VideoSourceStatus> next_source_status(VideoSourceStatus current,
                                                    SourceStatusEvent event) noexcept {
    return state::next_state(current, event);
}

}  // namespace vocroz::video
