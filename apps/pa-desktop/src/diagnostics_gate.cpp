// SPDX-License-Identifier: AGPL-3.0-only
//
// diagnostics_gate.h の実装。

#include "diagnostics_gate.h"

#include <type_traits>
#include <utility>
#include <variant>

#include "vocroz/control_protocol/json_codec.h"
#include "vocroz/control_protocol/state_names.h"

namespace vocroz::pa_desktop {
namespace {

namespace cp = control_protocol;

[[nodiscard]] std::string yes_no(bool value) {
    return value ? "あり" : "なし";
}

}  // namespace

DiagnosticsGate::DiagnosticsGate(cp::MessageChannel& ui, DiagnosticsGateHooks hooks)
    : ui_(ui), hooks_(std::move(hooks)), observer_(*this) {
    ui_.set_listener(&observer_);
}

DiagnosticsGate::~DiagnosticsGate() {
    ui_.set_listener(nullptr);
}

common::Result<void, cp::ChannelError> DiagnosticsGate::send(std::string_view message) {
    observe(message);
    return ui_.send(message);
}

void DiagnosticsGate::set_listener(cp::MessageListener* listener) {
    listener_.set(listener);
}

void DiagnosticsGate::tick() {
    std::optional<std::optional<std::filesystem::path>> finished;
    {
        const std::lock_guard lock{mutex_};
        finished.swap(finished_);
    }
    if (!finished) {
        return;
    }
    creating_ = false;
    ++revision_;
    publish();
    // 置いた場所は作る処理がエクスプローラーで開いているので、通知には含めない（パスには
    // ユーザー名が入り、通知の値として持ち回る必要もないため）。
    if (*finished) {
        send_to_ui(cp::Notice{.severity = cp::NoticeSeverity::kInfo,
                              .code = "diagnostic_report_created",
                              .params = {}});
    } else {
        send_to_ui(cp::Notice{.severity = cp::NoticeSeverity::kWarning,
                              .code = "diagnostic_report_failed",
                              .params = {}});
    }
}

void DiagnosticsGate::on_engine_detached() {
    const std::lock_guard lock{mutex_};
    observed_.engine_detached = true;
}

void DiagnosticsGate::on_ui_message(std::string_view message) {
    // UpdateGate と同じく、種類名で先に振り分けずにすべてデコードする（種類名の知識を
    // control-protocol の外に持たないため）。
    const auto decoded = cp::decode_ui_to_engine(message);
    if (decoded) {
        if (const auto* command = std::get_if<cp::DiscreteCommand>(&decoded.value())) {
            if (command->entity_id == kDiagnosticsEntityId ||
                std::holds_alternative<cp::CreateDiagnosticReport>(command->body)) {
                handle_command(*command);
                return;
            }
        }
    }
    listener_.deliver_message(message);
    if (decoded && std::holds_alternative<cp::Hello>(decoded.value())) {
        // 画面を開き直したときも今の状態を知らせる。
        publish();
    }
}

void DiagnosticsGate::handle_command(const cp::DiscreteCommand& command) {
    // 診断レポートのコマンドは "diagnostics" だけが受け、"diagnostics" はこのコマンドだけを受ける。
    if (command.entity_id != kDiagnosticsEntityId) {
        send_to_ui(cp::Reject{command.request_id, cp::ErrorCode::kNotFound});
        return;
    }
    if (command.expected_revision != revision_) {
        send_to_ui(cp::Reject{command.request_id, cp::ErrorCode::kRevisionConflict});
        return;
    }
    if (!std::holds_alternative<cp::CreateDiagnosticReport>(command.body) || creating_ ||
        !hooks_.make_report || !hooks_.run_in_background) {
        send_to_ui(cp::Reject{command.request_id, cp::ErrorCode::kInvalidState});
        return;
    }
    creating_ = true;
    ++revision_;
    send_to_ui(cp::Ack{command.request_id, revision_});
    publish();
    // 状態の説明はここで写し取り、作成用のスレッドには値で渡す。
    hooks_.run_in_background([this, lines = describe_observed()] {
        auto result = hooks_.make_report(lines);
        const std::lock_guard lock{mutex_};
        finished_ = std::move(result);
    });
}

void DiagnosticsGate::observe(std::string_view message) noexcept {
    try {
        const auto decoded = cp::decode_engine_to_ui(message);
        if (!decoded) {
            return;
        }
        const std::lock_guard lock{mutex_};
        std::visit(
            [this](const auto& event) {
                using Event = std::decay_t<decltype(event)>;
                auto read_session = [this](const cp::SessionInfo& session) {
                    observed_.mode = Observed::Mode::kHost;
                    observed_.engine_detached = false;
                    observed_.session_state = session.state;
                    observed_.output_state = session.output_device_state;
                    observed_.output_devices = session.output_devices.size();
                    observed_.midi_devices = session.midi_devices.size();
                };
                auto read_client = [this](const cp::ClientSnapshot& client) {
                    observed_.mode = Observed::Mode::kClient;
                    observed_.client_state = client.client_state;
                    observed_.input_devices = client.input_devices.size();
                    observed_.input_selected = client.selected_input_id.has_value();
                    observed_.input_missing = client.input_missing;
                    observed_.input_channels = client.input_channels;
                    observed_.output_devices = client.output_devices.size();
                    observed_.output_selected = client.selected_output_id.has_value();
                    observed_.output_missing = client.output_missing;
                };
                if constexpr (std::is_same_v<Event, cp::MixerSnapshotEvent>) {
                    read_session(event.snapshot.session);
                    observed_.channels = event.snapshot.channels.size();
                } else if constexpr (std::is_same_v<Event, cp::SessionUpdated>) {
                    read_session(event.session);
                } else if constexpr (std::is_same_v<Event, cp::ClientSnapshotEvent>) {
                    read_client(event.snapshot);
                } else if constexpr (std::is_same_v<Event, cp::ClientUpdated>) {
                    read_client(event.client);
                }
            },
            decoded.value());
    } catch (...) {
        // 読めなくても中継は止めない（読み取った状態はそのまま残す）。
    }
}

std::vector<std::string> DiagnosticsGate::describe_observed() const {
    Observed observed;
    {
        const std::lock_guard lock{mutex_};
        observed = observed_;
    }
    std::vector<std::string> lines;
    // 名前（セッション名、デバイス名）は利用者が付けられ、人名が入りうるので書かない。
    // 調査には状態と数で足りる。
    switch (observed.mode) {
        case Observed::Mode::kUnknown:
            lines.emplace_back("画面の状態: まだ届いていません");
            break;
        case Observed::Mode::kHost:
            if (observed.engine_detached) {
                lines.emplace_back("pa-engine: 接続していません（以下は最後に届いた状態）");
            }
            lines.push_back("セッション: " +
                            std::string{cp::canonical_name(observed.session_state)});
            lines.push_back(
                "出力デバイス: " + std::string{cp::canonical_name(observed.output_state)} +
                "、選べる数 " + std::to_string(observed.output_devices));
            lines.push_back("MIDI 入力デバイス: " + std::to_string(observed.midi_devices));
            lines.push_back("チャンネル（接続時）: " + std::to_string(observed.channels));
            break;
        case Observed::Mode::kClient:
            lines.push_back("子機: " + std::string{cp::canonical_name(observed.client_state)});
            lines.push_back("入力デバイス: 選択 " + yes_no(observed.input_selected) + "、抜去 " +
                            yes_no(observed.input_missing) + "、チャンネル数 " +
                            std::to_string(observed.input_channels) + "、選べる数 " +
                            std::to_string(observed.input_devices));
            lines.push_back("出力デバイス（返送）: 選択 " + yes_no(observed.output_selected) +
                            "、抜去 " + yes_no(observed.output_missing) + "、選べる数 " +
                            std::to_string(observed.output_devices));
            break;
    }
    return lines;
}

void DiagnosticsGate::publish() {
    send_to_ui(cp::DiagnosticsUpdated{cp::DiagnosticsInfo{
        .entity_id = std::string{kDiagnosticsEntityId},
        .revision = revision_,
        .state = creating_ ? cp::DiagnosticsState::kCreating : cp::DiagnosticsState::kIdle}});
}

void DiagnosticsGate::send_to_ui(const cp::EngineToUiMessage& message) {
    // UI の経路が閉じていれば届ける先がないので、失敗は捨てる。
    static_cast<void>(ui_.send(cp::encode_engine_to_ui(message)));
}

void DiagnosticsGate::Observer::on_message(std::string_view message) {
    owner_.on_ui_message(message);
}

void DiagnosticsGate::Observer::on_closed() {
    owner_.listener_.deliver_closed();
}

}  // namespace vocroz::pa_desktop
