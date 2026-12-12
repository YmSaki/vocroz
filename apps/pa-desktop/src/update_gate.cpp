// SPDX-License-Identifier: AGPL-3.0-only
//
// update_gate.h の実装。

#include "update_gate.h"

#include <map>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "vocroz/control_protocol/json_codec.h"
#include "vocroz/update/semantic_version.h"

namespace vocroz::pa_desktop {
namespace {

namespace cp = control_protocol;

[[nodiscard]] cp::UpdateState to_protocol(update::UpdatePhase phase) {
    switch (phase) {
        case update::UpdatePhase::kIdle:
            return cp::UpdateState::kIdle;
        case update::UpdatePhase::kChecking:
            return cp::UpdateState::kChecking;
        case update::UpdatePhase::kApplying:
            return cp::UpdateState::kApplying;
    }
    return cp::UpdateState::kIdle;
}

[[nodiscard]] cp::UpdateCheckResult to_protocol(update::CheckResult result) {
    switch (result) {
        case update::CheckResult::kUpToDate:
            return cp::UpdateCheckResult::kUpToDate;
        case update::CheckResult::kAvailable:
            return cp::UpdateCheckResult::kAvailable;
        case update::CheckResult::kRejected:
            return cp::UpdateCheckResult::kRejected;
        case update::CheckResult::kFailed:
            return cp::UpdateCheckResult::kFailed;
    }
    return cp::UpdateCheckResult::kFailed;
}

[[nodiscard]] cp::ErrorCode to_protocol(update::UpdateRequestError error) {
    switch (error) {
        case update::UpdateRequestError::kBusy:
        case update::UpdateRequestError::kNoUpdate:
        case update::UpdateRequestError::kSessionActive:
            return cp::ErrorCode::kInvalidState;
        case update::UpdateRequestError::kLaunchFailed:
            return cp::ErrorCode::kEngineError;
    }
    return cp::ErrorCode::kEngineError;
}

[[nodiscard]] bool is_update_command(const cp::DiscreteCommandBody& body) {
    return std::holds_alternative<cp::CheckUpdate>(body) ||
           std::holds_alternative<cp::ApplyUpdate>(body);
}

// 子機は、未接続（DISCONNECTED）と失敗（FAILED）のときだけ、本番中ではない。
[[nodiscard]] bool client_busy(cp::ClientState state) {
    return state != cp::ClientState::kDisconnected && state != cp::ClientState::kFailed;
}

}  // namespace

UpdateGate::UpdateGate(cp::MessageChannel& ui, update::ports::UpdaterLauncher& launcher,
                       const common::Clock& clock, bool automatic_checks,
                       std::function<void()> on_applying)
    : ui_(ui),
      monitor_(launcher, clock, automatic_checks),
      on_applying_(std::move(on_applying)),
      observer_(*this) {
    ui_.set_listener(&observer_);
}

UpdateGate::~UpdateGate() {
    ui_.set_listener(nullptr);
}

common::Result<void, cp::ChannelError> UpdateGate::send(std::string_view message) {
    observe(message);
    return ui_.send(message);
}

void UpdateGate::set_listener(cp::MessageListener* listener) {
    listener_.set(listener);
}

void UpdateGate::tick() {
    const auto before = monitor_.status().revision;
    const auto finished = monitor_.poll();
    if (monitor_.status().revision != before) {
        publish();
    }
    if (finished) {
        report(*finished);
    }
}

void UpdateGate::on_engine_detached() noexcept {
    session_busy_.store(true, std::memory_order_release);
}

void UpdateGate::on_ui_message(std::string_view message) {
    // set_gain も含めてすべてデコードする。種類名で先に振り分けると control-protocol の種類名を
    // ここにも持つことになるうえ、UI のプロセスでのデコードの負荷は音声に影響しない。
    const auto decoded = cp::decode_ui_to_engine(message);
    if (decoded) {
        if (const auto* command = std::get_if<cp::DiscreteCommand>(&decoded.value())) {
            if (command->entity_id == kUpdateEntityId || is_update_command(command->body)) {
                handle_command(*command);
                return;
            }
        }
    }
    // デコードできないものも奥へ渡し、拒否とログは受け取る側に任せる。
    listener_.deliver_message(message);
    if (decoded && std::holds_alternative<cp::Hello>(decoded.value())) {
        // 画面を開き直したときも今の状態を知らせる。スナップショットは奥から届くので、
        // 更新の状態はそれとは別のイベントで送る。
        publish();
    }
}

void UpdateGate::handle_command(const cp::DiscreteCommand& command) {
    const auto result = apply(command);
    if (!result) {
        send_to_ui(cp::Reject{command.request_id, result.error()});
        return;
    }
    send_to_ui(cp::Ack{command.request_id, result.value()});
    publish();
    if (monitor_.status().phase == update::UpdatePhase::kApplying && on_applying_) {
        on_applying_();
    }
}

common::Result<cp::Revision, cp::ErrorCode> UpdateGate::apply(const cp::DiscreteCommand& command) {
    // 更新のコマンドは "update" だけが受け、"update" は更新のコマンドだけを受ける。
    if (command.entity_id != kUpdateEntityId) {
        return common::make_unexpected(cp::ErrorCode::kNotFound);
    }
    if (command.expected_revision != monitor_.status().revision) {
        return common::make_unexpected(cp::ErrorCode::kRevisionConflict);
    }
    common::Result<void, update::UpdateRequestError> result =
        common::make_unexpected(update::UpdateRequestError::kBusy);
    if (std::holds_alternative<cp::CheckUpdate>(command.body)) {
        result = monitor_.request_check();
    } else if (std::holds_alternative<cp::ApplyUpdate>(command.body)) {
        result = monitor_.request_apply(session_busy_.load(std::memory_order_acquire));
    } else {
        return common::make_unexpected(cp::ErrorCode::kInvalidState);
    }
    if (!result) {
        return common::make_unexpected(to_protocol(result.error()));
    }
    return monitor_.status().revision;
}

void UpdateGate::observe(std::string_view message) noexcept {
    try {
        const auto decoded = cp::decode_engine_to_ui(message);
        if (!decoded) {
            return;
        }
        std::visit(
            [this](const auto& event) {
                using Event = std::decay_t<decltype(event)>;
                if constexpr (std::is_same_v<Event, cp::MixerSnapshotEvent>) {
                    session_busy_.store(event.snapshot.session.state != cp::SessionState::kIdle,
                                        std::memory_order_release);
                } else if constexpr (std::is_same_v<Event, cp::SessionUpdated>) {
                    session_busy_.store(event.session.state != cp::SessionState::kIdle,
                                        std::memory_order_release);
                } else if constexpr (std::is_same_v<Event, cp::ClientSnapshotEvent>) {
                    session_busy_.store(client_busy(event.snapshot.client_state),
                                        std::memory_order_release);
                } else if constexpr (std::is_same_v<Event, cp::ClientUpdated>) {
                    session_busy_.store(client_busy(event.client.client_state),
                                        std::memory_order_release);
                }
            },
            decoded.value());
    } catch (...) {
        // 読めなくても中継は止めない（読み取った状態はそのまま残す）。
    }
}

void UpdateGate::report(const update::CheckReport& report) {
    const auto& available = monitor_.status().available;
    if (report.result == update::CheckResult::kAvailable && available &&
        (report.newly_available || report.requested_by_user)) {
        send_to_ui(cp::Notice{.severity = cp::NoticeSeverity::kInfo,
                              .code = "update_available",
                              .params = {{"version", update::to_string(*available)}}});
        return;
    }
    // 自動の確認の結果は、新しい版が見つかったときだけ知らせる（毎日の確認で邪魔をしないため）。
    if (!report.requested_by_user) {
        return;
    }
    switch (report.result) {
        case update::CheckResult::kUpToDate:
            send_to_ui(cp::Notice{
                .severity = cp::NoticeSeverity::kInfo, .code = "update_up_to_date", .params = {}});
            return;
        case update::CheckResult::kAvailable:
        case update::CheckResult::kRejected:
        case update::CheckResult::kFailed:
            send_to_ui(cp::Notice{.severity = cp::NoticeSeverity::kWarning,
                                  .code = "update_check_failed",
                                  .params = {}});
            return;
    }
}

void UpdateGate::publish() {
    send_to_ui(cp::UpdateUpdated{info()});
}

void UpdateGate::send_to_ui(const cp::EngineToUiMessage& message) {
    // UI の経路が閉じていれば届ける先がないので、失敗は捨てる。
    static_cast<void>(ui_.send(cp::encode_engine_to_ui(message)));
}

cp::UpdateInfo UpdateGate::info() const {
    const auto& status = monitor_.status();
    cp::UpdateInfo info;
    info.entity_id = std::string{kUpdateEntityId};
    info.revision = status.revision;
    info.state = to_protocol(status.phase);
    if (status.available) {
        info.available_version = update::to_string(*status.available);
    }
    if (status.last_check) {
        info.last_check = to_protocol(*status.last_check);
    }
    return info;
}

void UpdateGate::Observer::on_message(std::string_view message) {
    owner_.on_ui_message(message);
}

void UpdateGate::Observer::on_closed() {
    owner_.listener_.deliver_closed();
}

}  // namespace vocroz::pa_desktop
