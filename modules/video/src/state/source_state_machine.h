// SPDX-License-Identifier: AGPL-3.0-only
//
// ソースの取り込みの状態（VideoSourceStatus）の有限状態機械（AGENTS.md 6.1）。
// 失われた対象には、選び直すか pa-video が起動し直す（kReset）まで戻らない。同じ ID のソースが
// 別の対象を勝手に取り込み始めないようにするため（フェイルセーフ）。
#pragma once

#include <optional>

#include "vocroz/video/source_status.h"

namespace vocroz::video::state {

/// 状態 current でイベント event が起きたときの次の状態を返す。
/// @return 次の状態。その状態で受け付けないイベントなら std::nullopt
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] std::optional<VideoSourceStatus> next_state(VideoSourceStatus current,
                                                          SourceStatusEvent event) noexcept;

}  // namespace vocroz::video::state
