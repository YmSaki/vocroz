// SPDX-License-Identifier: AGPL-3.0-only
//
// isolated_plugin_instance.h の実装。

#include "isolated_plugin_instance.h"

#include <utility>
#include <variant>

namespace vocroz::plugin_host {

using common::make_unexpected;

IsolatedPluginInstance::IsolatedPluginInstance(std::unique_ptr<IsolatedHostClient> client,
                                               std::shared_ptr<IsolatedPluginProcessor> processor,
                                               IsolatedRequestTimeouts timeouts)
    : client_(std::move(client)), processor_(std::move(processor)), timeouts_(timeouts) {
    // ホストが落ちたら、次のブロックから処理を失敗にする。グラフがノードを無音にし、失敗の印を
    // 立てる。処理はグラフが持っている間は生きているので、弱い参照で渡す。
    client_->set_lost_handler([weak = std::weak_ptr(processor_)] {
        if (const auto processor = weak.lock()) {
            processor->mark_host_lost();
        }
    });
}

IsolatedPluginInstance::~IsolatedPluginInstance() {
    // グラフがまだ処理を持っていても、ホストを終えたら次のブロックから失敗（無音）になるだけで、
    // 共有メモリは処理が持っているので壊れない。破棄の前に手放されているのが普通。
    client_->shutdown(timeouts_.shutdown);
}

std::shared_ptr<audio_core::PluginProcessor> IsolatedPluginInstance::processor() const {
    return processor_;
}

common::Result<std::vector<std::uint8_t>, session::PluginStateError>
IsolatedPluginInstance::save_state() {
    auto reply = client_->request(HostSaveStateRequest{}, timeouts_.request);
    if (!reply) {
        return make_unexpected(session::PluginStateError::kRejected);
    }
    if (auto* state = std::get_if<HostStateReply>(&*reply)) {
        return std::move(state->state);
    }
    return make_unexpected(session::PluginStateError::kRejected);
}

common::Result<void, session::PluginStateError> IsolatedPluginInstance::restore_state(
    std::span<const std::uint8_t> state) {
    auto reply = client_->request(
        HostRestoreStateRequest{std::vector<std::uint8_t>(state.begin(), state.end())},
        timeouts_.request);
    if (!reply || !std::holds_alternative<HostDoneReply>(*reply)) {
        return make_unexpected(session::PluginStateError::kRejected);
    }
    return {};
}

common::Result<void, session::PluginEditorError> IsolatedPluginInstance::open_editor(
    std::string_view title) {
    const std::uint64_t closed_before = client_->editor_closed_count();
    auto reply = client_->request(HostOpenEditorRequest{std::string{title}}, timeouts_.request);
    if (!reply || !std::holds_alternative<HostDoneReply>(*reply)) {
        return make_unexpected(session::PluginEditorError::kOpenFailed);
    }
    client_->mark_editor_opened(closed_before);
    return {};
}

void IsolatedPluginInstance::close_editor() const {
    if (!client_->is_editor_open()) {
        return;
    }
    // 閉じられなくても（ホストが止まっている）、インスタンスを破棄すればホストごと閉じる。
    (void)client_->request(HostCloseEditorRequest{}, timeouts_.request);
    client_->mark_editor_closed();
}

bool IsolatedPluginInstance::is_editor_open() const noexcept {
    return client_->is_editor_open();
}

}  // namespace vocroz::plugin_host
