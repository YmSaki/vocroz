// SPDX-License-Identifier: AGPL-3.0-only
//
// update_monitor.h の実装。

#include "vocroz/update/update_monitor.h"

#include <string_view>

#include "vocroz/update/updater_exit_code.h"

namespace vocroz::update {
namespace {

// pa-updater が標準出力に書いた 1 行目を、前後の空白と改行を除いて取り出す。
// Windows のコンソールの出力は CRLF で終わるため。
[[nodiscard]] std::string_view first_line(std::string_view output) noexcept {
    const auto end = output.find_first_of("\r\n");
    auto line = output.substr(0, end);
    const auto first = line.find_first_not_of(' ');
    if (first == std::string_view::npos) {
        return {};
    }
    line.remove_prefix(first);
    line = line.substr(0, line.find_last_not_of(' ') + 1);
    return line;
}

}  // namespace

UpdateMonitor::UpdateMonitor(ports::UpdaterLauncher& launcher, const common::Clock& clock,
                             bool automatic_checks)
    : launcher_(launcher),
      clock_(clock),
      automatic_checks_(automatic_checks),
      next_check_(clock.now()) {}

std::optional<CheckReport> UpdateMonitor::poll() {
    if (pending_report_) {
        auto report = pending_report_;
        pending_report_.reset();
        return report;
    }
    if (status_.phase == UpdatePhase::kChecking) {
        if (const auto exit = launcher_.poll_check()) {
            return finish_check(*exit);
        }
        return std::nullopt;
    }
    if (status_.phase == UpdatePhase::kIdle && automatic_checks_ && clock_.now() >= next_check_) {
        start_check(/*requested_by_user=*/false);
        if (pending_report_) {
            auto report = pending_report_;
            pending_report_.reset();
            return report;
        }
    }
    return std::nullopt;
}

common::Result<void, UpdateRequestError> UpdateMonitor::request_check() {
    if (status_.phase != UpdatePhase::kIdle) {
        return common::make_unexpected(UpdateRequestError::kBusy);
    }
    start_check(/*requested_by_user=*/true);
    return {};
}

common::Result<void, UpdateRequestError> UpdateMonitor::request_apply(bool session_active) {
    if (status_.phase != UpdatePhase::kIdle) {
        return common::make_unexpected(UpdateRequestError::kBusy);
    }
    if (!status_.available) {
        return common::make_unexpected(UpdateRequestError::kNoUpdate);
    }
    // 本番中は適用しない。pa-updater も pa-engine のミューテックスで同じ判断をするが、
    // 子機モードにはミューテックスがないので、ここでも止める。
    if (session_active) {
        return common::make_unexpected(UpdateRequestError::kSessionActive);
    }
    if (!launcher_.start_apply()) {
        return common::make_unexpected(UpdateRequestError::kLaunchFailed);
    }
    status_.phase = UpdatePhase::kApplying;
    bump();
    return {};
}

void UpdateMonitor::start_check(bool requested_by_user) {
    // 失敗しても次の確認は 24 時間後にする。起動できない環境（開発用のビルドなど）で
    // 毎秒起動を試みないため。
    next_check_ = clock_.now() + kAutomaticCheckInterval;
    if (!launcher_.start_check()) {
        status_.last_check = CheckResult::kFailed;
        bump();
        pending_report_ = CheckReport{.result = CheckResult::kFailed,
                                      .requested_by_user = requested_by_user,
                                      .newly_available = false};
        return;
    }
    check_requested_by_user_ = requested_by_user;
    status_.phase = UpdatePhase::kChecking;
    bump();
}

CheckReport UpdateMonitor::finish_check(const ports::UpdaterExit& exit) {
    CheckResult result = CheckResult::kFailed;
    bool newly_available = false;
    switch (exit.code) {
        case kUpdaterExitOk:
            // 配信先のないビルドも 0 を返す。どちらも適用するものはない。
            result = CheckResult::kUpToDate;
            status_.available.reset();
            break;
        case kUpdaterExitUpdateStaged:
            // 版がわからなければ表示も適用の確認もできないので、確認の失敗として扱う。
            if (const auto version = parse_semantic_version(first_line(exit.output))) {
                result = CheckResult::kAvailable;
                newly_available = status_.available != version;
                status_.available = version;
            }
            break;
        case kUpdaterExitRejected:
            // pa-updater はダウンロードしたものを捨てているので、適用できるものはない。
            result = CheckResult::kRejected;
            status_.available.reset();
            break;
        default:
            // 通信の失敗などでは、前に検証済みのパッケージが残っているので、知っている版は残す。
            break;
    }
    status_.phase = UpdatePhase::kIdle;
    status_.last_check = result;
    bump();
    return CheckReport{.result = result,
                       .requested_by_user = check_requested_by_user_,
                       .newly_available = newly_available};
}

void UpdateMonitor::bump() noexcept {
    ++status_.revision;
}

}  // namespace vocroz::update
