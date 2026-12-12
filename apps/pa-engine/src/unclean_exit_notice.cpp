// SPDX-License-Identifier: AGPL-3.0-only
//
// unclean_exit_notice.h の実装。

#include "unclean_exit_notice.h"

#include <string>
#include <variant>

namespace vocroz::engine {

void UncleanExitNotice::after_ui_message(const control_protocol::UiToEngineMessage& message) {
    if (!pending_ || !std::holds_alternative<control_protocol::Hello>(message)) {
        return;
    }
    // 画面を読み込み直すたびに出すと、同じ警告が何度も出て本番中の邪魔になるので 1 回だけにする。
    pending_ = false;
    ui_.publish(control_protocol::Notice{.severity = control_protocol::NoticeSeverity::kWarning,
                                         .code = std::string{kUncleanExitNoticeCode},
                                         .params = {}});
}

}  // namespace vocroz::engine
