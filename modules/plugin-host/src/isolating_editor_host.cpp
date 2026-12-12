// SPDX-License-Identifier: AGPL-3.0-only
//
// isolating_editor_host.h の実装と、make_isolating_editor_host()（factories.h）。

#include "isolating_editor_host.h"

#include <utility>

#include "vocroz/plugin_host/factories.h"

#include "isolated_plugin_instance.h"

namespace vocroz::plugin_host {

IsolatingEditorHost::IsolatingEditorHost(std::unique_ptr<session::PluginEditorHost> in_process)
    : in_process_(std::move(in_process)) {}

common::Result<void, session::PluginEditorError> IsolatingEditorHost::open(
    session::PluginInstance& instance, std::string_view title) {
    if (auto* isolated = dynamic_cast<IsolatedPluginInstance*>(&instance)) {
        return isolated->open_editor(title);
    }
    if (!in_process_) {
        return common::make_unexpected(session::PluginEditorError::kNotSupported);
    }
    return in_process_->open(instance, title);
}

void IsolatingEditorHost::close(const session::PluginInstance& instance) {
    if (const auto* isolated = dynamic_cast<const IsolatedPluginInstance*>(&instance)) {
        isolated->close_editor();
        return;
    }
    if (in_process_) {
        in_process_->close(instance);
    }
}

bool IsolatingEditorHost::is_open(const session::PluginInstance& instance) const {
    if (const auto* isolated = dynamic_cast<const IsolatedPluginInstance*>(&instance)) {
        return isolated->is_editor_open();
    }
    return in_process_ && in_process_->is_open(instance);
}

void IsolatingEditorHost::close_all() {
    if (in_process_) {
        in_process_->close_all();
    }
}

std::unique_ptr<session::PluginEditorHost> make_isolating_editor_host(
    std::unique_ptr<session::PluginEditorHost> in_process) {
    return std::make_unique<IsolatingEditorHost>(std::move(in_process));
}

}  // namespace vocroz::plugin_host
