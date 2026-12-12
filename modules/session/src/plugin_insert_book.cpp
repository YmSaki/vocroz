// SPDX-License-Identifier: AGPL-3.0-only
//
// 挿入ごとのプラグインの読み込みの状態の実装。

#include "plugin_insert_book.h"

#include <algorithm>
#include <utility>

namespace vocroz::session {
namespace {

InsertFailure failure_of(PluginLoadError error) noexcept {
    switch (error) {
        case PluginLoadError::kNotFound:
            return InsertFailure::kNotFound;
        case PluginLoadError::kInstantiateFailed:
            return InsertFailure::kInstantiateFailed;
        case PluginLoadError::kUnsupportedLayout:
            return InsertFailure::kUnsupportedLayout;
        case PluginLoadError::kHostLost:
            return InsertFailure::kHostLost;
        case PluginLoadError::kNotResponding:
            return InsertFailure::kNotResponding;
    }
    return InsertFailure::kInstantiateFailed;
}

// 処理中の失敗の区分を、挿入が失敗した理由にする。
InsertFailure failure_of(audio_core::PluginProcessStatus reason) noexcept {
    switch (reason) {
        case audio_core::PluginProcessStatus::kOk:
        case audio_core::PluginProcessStatus::kFailed:
            return InsertFailure::kProcessingFailed;
        case audio_core::PluginProcessStatus::kHostLost:
            return InsertFailure::kHostLost;
        case audio_core::PluginProcessStatus::kNotResponding:
            return InsertFailure::kNotResponding;
    }
    return InsertFailure::kProcessingFailed;
}

PluginExecution execution_of(const std::string& plugin_id, std::span<const std::string> trusted) {
    return std::find(trusted.begin(), trusted.end(), plugin_id) != trusted.end()
               ? PluginExecution::kInProcess
               : PluginExecution::kIsolated;
}

}  // namespace

PluginInsertBook::PluginInsertBook(PluginRack& rack) : rack_(rack) {}

void PluginInsertBook::reconcile(std::span<const control_protocol::RoutingInsert> inserts,
                                 std::span<const PluginDescription> plugins,
                                 std::span<const SavedPluginState> saved,
                                 std::span<const std::string> trusted) {
    // なくなった挿入と、プラグインを替えた挿入を先に手放す。同じ entity_id で読み込み直す前に
    // 破棄を依頼しておく（PluginRack の契約）。
    for (auto it = slots_.begin(); it != slots_.end();) {
        const auto kept = std::find_if(inserts.begin(), inserts.end(), [&](const auto& insert) {
            return insert.entity_id == it->first && insert.plugin_id == it->second.plugin_id;
        });
        if (kept == inserts.end()) {
            rack_.release(it->first);
            it = slots_.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& insert : inserts) {
        if (slots_.contains(insert.entity_id)) {
            continue;
        }
        InsertSlot slot;
        slot.plugin_id = insert.plugin_id;
        request(insert.entity_id, slot, plugins, saved, trusted, false);
        slots_.emplace(insert.entity_id, std::move(slot));
    }
}

bool PluginInsertBook::reload(const std::string& insert_id,
                              std::span<const PluginDescription> plugins,
                              std::span<const SavedPluginState> saved,
                              std::span<const std::string> trusted) {
    const auto it = slots_.find(insert_id);
    if (it == slots_.end()) {
        return false;
    }
    request(insert_id, it->second, plugins, saved, trusted, true);
    return true;
}

std::vector<std::string> PluginInsertBook::reload_plugin(const std::string& plugin_id,
                                                         std::span<const PluginDescription> plugins,
                                                         std::span<const SavedPluginState> saved,
                                                         std::span<const std::string> trusted) {
    std::vector<std::string> reloaded;
    for (auto& [id, slot] : slots_) {
        if (slot.plugin_id == plugin_id) {
            request(id, slot, plugins, saved, trusted, true);
            reloaded.push_back(id);
        }
    }
    return reloaded;
}

void PluginInsertBook::request(const std::string& insert_id, InsertSlot& slot,
                               std::span<const PluginDescription> plugins,
                               std::span<const SavedPluginState> saved,
                               std::span<const std::string> trusted, bool reload) {
    // 前のインスタンスの処理と失敗の印は使わない。新しいインスタンスには新しい印を作る
    // （PluginFault は一度立てたら下ろさないため）。
    slot.processor.reset();
    slot.fault.reset();
    slot.failure.reset();
    const auto description =
        std::find_if(plugins.begin(), plugins.end(),
                     [&](const PluginDescription& d) { return d.identifier == slot.plugin_id; });
    if (description == plugins.end()) {
        // 検証は一覧にあるプラグインだけを通すが、適用の後で一覧が変わることがある。
        if (reload) {
            rack_.release(insert_id);
        }
        slot.state = InsertLoadState::kFailed;
        slot.failure = InsertFailure::kNotFound;
        return;
    }
    slot.state = InsertLoadState::kLoading;
    slot.ticket = next_ticket_++;
    // プラグインを替えた挿入には、前のプラグインの状態を渡さない。形式が違うため。
    const auto state = std::find_if(saved.begin(), saved.end(), [&](const SavedPluginState& s) {
        return s.insert_id == insert_id && s.plugin_id == slot.plugin_id;
    });
    const auto bytes = state == saved.end() ? std::span<const std::uint8_t>{}
                                            : std::span<const std::uint8_t>{state->state};
    const auto execution = execution_of(slot.plugin_id, trusted);
    if (reload) {
        rack_.reload(insert_id, slot.ticket, *description, bytes, execution);
    } else {
        rack_.load(insert_id, slot.ticket, *description, bytes, execution);
    }
}

bool PluginInsertBook::on_loaded(const std::string& insert_id, PluginLoadTicket ticket,
                                 PluginLoadResult result) {
    const auto it = slots_.find(insert_id);
    if (it == slots_.end() || it->second.ticket != ticket ||
        it->second.state != InsertLoadState::kLoading) {
        return false;
    }
    auto& slot = it->second;
    if (!result || !result.value()) {
        slot.state = InsertLoadState::kFailed;
        slot.failure = result ? InsertFailure::kInstantiateFailed : failure_of(result.error());
        return true;
    }
    slot.state = InsertLoadState::kReady;
    slot.processor = std::move(result).value();
    slot.fault = std::make_shared<audio_core::PluginFault>();
    return true;
}

std::vector<std::string> PluginInsertBook::collect_faults() {
    std::vector<std::string> failed;
    for (auto& [id, slot] : slots_) {
        if (slot.state == InsertLoadState::kReady && slot.fault->raised()) {
            slot.state = InsertLoadState::kFailed;
            slot.failure = failure_of(slot.fault->reason());
            failed.push_back(id);
        }
    }
    return failed;
}

std::vector<InsertedPlugin> PluginInsertBook::ready_for(
    std::span<const control_protocol::RoutingInsert> inserts) const {
    std::vector<InsertedPlugin> ready;
    for (const auto& insert : inserts) {
        const auto it = slots_.find(insert.entity_id);
        if (it != slots_.end() && it->second.plugin_id == insert.plugin_id &&
            it->second.state == InsertLoadState::kReady) {
            ready.push_back(
                InsertedPlugin{insert.entity_id, it->second.processor, it->second.fault});
        }
    }
    return ready;
}

const InsertSlot* PluginInsertBook::find(const std::string& insert_id) const {
    const auto it = slots_.find(insert_id);
    return it == slots_.end() ? nullptr : &it->second;
}

}  // namespace vocroz::session
