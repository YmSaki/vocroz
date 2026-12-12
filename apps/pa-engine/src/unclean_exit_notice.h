// SPDX-License-Identifier: AGPL-3.0-only
//
// 前回のエンジンが異常終了していたことを、再起動の後に UI へ知らせる。
// UI が hello でスナップショットを受け取った直後に、非モーダルの警告（notice）を 1 回だけ送る。
// スナップショットより前に送ると、読み込み直したばかりの画面が通知を受け取れないため、
// hello に応えた後に送る（docs/adr/0052-engine-lost-and-unclean-exit.md）。
#pragma once

#include <string_view>

#include "vocroz/control_protocol/commands.h"
#include "vocroz/session/ports/ui_event_sink.h"

#include "previous_exit.h"

namespace vocroz::engine {

/// 前回の異常終了の通知の種別（UI の文字列リソースの notice.<code>）。
inline constexpr std::string_view kUncleanExitNoticeCode = "engine_unclean_exit";

/// 前回の異常終了を、最初の hello の後に 1 回だけ知らせる。
/// スレッド安全性: コントロールスレッドからだけ呼ぶ。
class UncleanExitNotice {
public:
    /// @param ui       通知の送り先。このオブジェクトより長く生存させる
    /// @param previous 前回の終わり方。kUnclean のときだけ知らせる
    UncleanExitNotice(session::UiEventSink& ui, PreviousExit previous) noexcept
        : ui_(ui), pending_(previous == PreviousExit::kUnclean) {}

    /// UI からのメッセージを session が処理した後に呼ぶ。hello
    /// なら、まだ知らせていなければ知らせる。
    /// @param message session が処理したメッセージ
    void after_ui_message(const control_protocol::UiToEngineMessage& message);

private:
    session::UiEventSink& ui_;
    bool pending_;
};

}  // namespace vocroz::engine
