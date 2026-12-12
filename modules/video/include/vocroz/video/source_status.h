// SPDX-License-Identifier: AGPL-3.0-only
//
// ソースの取り込みの状態と、その遷移。
// 対象が失われたら（ウィンドウが閉じた、モニターが外れた、静止画のファイルが消えた）LOST にし、
// そのソースのレイヤーは何も描かない。ほかのウィンドウや画面へは暗黙に切り替えない
// （AGENTS.md 1.2 のフェイルセーフ）。LOST から戻すのは、オペレーターが対象を選び直したときと、
// pa-video が起動し直して保存した識別子で探し直したときだけにする（どちらも kReset）。
#pragma once

#include <cstdint>
#include <optional>

namespace vocroz::video {

/// ソースの取り込みの状態。観測値なので、変わっても revision は進めない。
enum class VideoSourceStatus {
    kPending,  ///< PENDING: pa-video がまだ対象を探していない（起動前、選び直した直後）
    kActive,  ///< ACTIVE: 対象を取り込んでいる
    kLost,    ///< LOST: 対象が失われた。レイヤーは透明になる
    kUnsupported,  ///< UNSUPPORTED: この PC では取り込めない（Windows 10 1903 より前など）
};

/// ソースの状態を進めるイベント。
enum class SourceStatusEvent : std::uint8_t {
    kAcquired,  ///< pa-video が対象を見つけて取り込み始めた
    kLost,  ///< 対象が失われたか、保存した識別子の対象が見つからなかった
    kUnsupported,  ///< 取り込みの方式がこの PC で使えない
    kReset,        ///< 対象を選び直したか、pa-video が起動し直した。探し直す
};

/// 状態 current でイベント event が起きたときの次の状態を返す。
/// @return 次の状態。その状態で受け付けないイベント（LOST の後の kAcquired など）なら
///         std::nullopt
/// スレッド安全性: 純粋関数で、どのスレッドからも呼び出し可能。
[[nodiscard]] std::optional<VideoSourceStatus> next_source_status(VideoSourceStatus current,
                                                                  SourceStatusEvent event) noexcept;

}  // namespace vocroz::video
