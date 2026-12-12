// SPDX-License-Identifier: AGPL-3.0-only
//
// ルーティングの状態と遷移の規則の実装。

#include "routing_book.h"

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

#include "vocroz/session/entity_ids.h"

#include "detail/revision_utils.h"
#include "routing_validator.h"
#include "session_constants.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::ErrorCode;

/// 構成のバス、音源、センドのレベルを、この順に並べて作る。
/// 前の構成にあった entity_id
/// のレベルは引き継ぎ、本番中にフェーダーやミュートが戻らないようにする。
std::vector<cp::RouteLevel> levels_for(const cp::RoutingConfig& config,
                                       const std::vector<cp::RouteLevel>& previous) {
    std::vector<cp::RouteLevel> levels;
    levels.reserve(config.buses.size() + config.instruments.size() + config.sends.size());
    const auto carry = [&](const std::string& entity_id) {
        const auto it = std::find_if(previous.begin(), previous.end(), [&](const auto& level) {
            return level.entity_id == entity_id;
        });
        if (it != previous.end()) {
            levels.push_back(*it);
        } else {
            // 初期ミュート: 新しいバス、音源、センドはミュートで作る。プリフェーダーのセンドも
            // 送り元のフェーダーに関わらず無音で始まり、読み込んだ VSTi が既定の状態で音を
            // 出しても後段へ流さない。
            levels.push_back(cp::RouteLevel{entity_id, 1, 0.0, true});
        }
    };
    for (const auto& bus : config.buses) {
        carry(bus.entity_id);
    }
    for (const auto& instrument : config.instruments) {
        carry(instrument.entity_id);
    }
    for (const auto& send : config.sends) {
        carry(send.entity_id);
    }
    return levels;
}

}  // namespace

RoutingBook::RoutingBook() {
    info_.entity_id = kRoutingEntityId;
    info_.revision = 1;
}

void RoutingBook::stage(cp::RoutingConfig config, std::span<const std::string> strip_ids) {
    auto check = check_routing(config, strip_ids, plugins_);
    info_.staged = cp::StagedRouting{std::move(config), std::move(check)};
    detail::bump_revision(info_.revision);
}

common::Result<void, ErrorCode> RoutingBook::discard() {
    if (!info_.staged) {
        return common::make_unexpected(ErrorCode::kInvalidState);
    }
    info_.staged.reset();
    detail::bump_revision(info_.revision);
    return {};
}

common::Result<void, ErrorCode> RoutingBook::prepare_commit(
    bool approve_feedback, std::span<const std::string> strip_ids) {
    if (!info_.staged) {
        return common::make_unexpected(ErrorCode::kInvalidState);
    }
    // ステージングのあとでストリップが削除されていることがあるので、適用の直前に検証し直す。
    info_.staged->check = check_routing(info_.staged->config, strip_ids, plugins_);
    const auto& check = info_.staged->check;
    if (check.issue || (check.needs_approval && !approve_feedback)) {
        return common::make_unexpected(ErrorCode::kInvalidState);
    }
    return {};
}

void RoutingBook::commit() {
    auto staged = std::move(*info_.staged);
    info_.staged.reset();
    info_.levels = levels_for(staged.config, info_.levels);
    info_.feedback_approved = staged.check.needs_approval;
    info_.applied = std::move(staged.config);
    detail::bump_revision(info_.revision);
}

void RoutingBook::set_plugins(std::vector<PluginDescription> plugins,
                              std::span<const std::string> strip_ids) {
    plugins_ = std::move(plugins);
    if (info_.staged) {
        // 検証の結果は観測値なので、変わっても revision は進めない。
        info_.staged->check = check_routing(info_.staged->config, strip_ids, plugins_);
    }
}

cp::RouteLevel* RoutingBook::find_level(const std::string& entity_id) noexcept {
    const auto it = std::find_if(info_.levels.begin(), info_.levels.end(),
                                 [&](const auto& level) { return level.entity_id == entity_id; });
    return it == info_.levels.end() ? nullptr : &*it;
}

bool RoutingBook::forget_strip(const std::string& strip_id,
                               std::span<const std::string> strip_ids) {
    auto& applied = info_.applied;
    const auto sends_before = applied.sends.size();
    const auto delays_before = applied.input_delays.size();
    const auto inserts_before = applied.inserts.size();
    const auto midi_before = applied.midi_routes.size();
    std::erase_if(applied.sends,
                  [&](const auto& send) { return send.from == strip_id || send.to == strip_id; });
    std::erase_if(applied.input_delays,
                  [&](const auto& delay) { return delay.strip_id == strip_id; });
    std::erase_if(applied.inserts, [&](const auto& insert) { return insert.target == strip_id; });
    std::erase_if(applied.midi_routes, [&](const cp::RoutingMidiRoute& route) {
        return route.source_kind == cp::MidiSourceKind::kStrip && route.source_id == strip_id;
    });
    const bool changed =
        applied.sends.size() != sends_before || applied.input_delays.size() != delays_before ||
        applied.inserts.size() != inserts_before || applied.midi_routes.size() != midi_before;
    if (changed) {
        info_.levels = levels_for(applied, info_.levels);
        detail::bump_revision(info_.revision);
    }
    if (info_.staged) {
        // 検証の結果は観測値なので、変わっても revision は進めない。
        info_.staged->check = check_routing(info_.staged->config, strip_ids, plugins_);
    }
    return changed;
}

cp::RoutingConfig without_strip_references(cp::RoutingConfig config) {
    // ストリップの entity_id には決まった接頭辞がないので、構成の中で定義されていない端点を
    // ストリップとみなす。
    const auto defined = [&](const std::string& id) {
        const auto has = [&](const auto& items) {
            return std::any_of(items.begin(), items.end(),
                               [&](const auto& item) { return item.entity_id == id; });
        };
        return id == kMasterEntityId || has(config.buses) || has(config.outputs) ||
               has(config.delays) || has(config.instruments);
    };
    std::erase_if(config.sends,
                  [&](const auto& send) { return !defined(send.from) || !defined(send.to); });
    std::erase_if(config.inserts, [&](const auto& insert) { return !defined(insert.target); });
    // 子機の MIDI の経路はストリップを指すので保存しない。デバイスの経路はポートの永続 ID で
    // 指すので、次の起動でも同じポートを指す（docs/adr/0056-instrument-and-midi-routing.md）。
    std::erase_if(config.midi_routes, [](const cp::RoutingMidiRoute& route) {
        return route.source_kind == cp::MidiSourceKind::kStrip;
    });
    config.input_delays.clear();
    return config;
}

cp::RoutingConfig without_instruments(cp::RoutingConfig config,
                                      const std::function<bool(const std::string&)>& removed) {
    std::erase_if(config.instruments, [&](const cp::RoutingInstrument& instrument) {
        return removed(instrument.entity_id);
    });
    const auto gone = [&](const std::string& id) {
        return id.starts_with(kInstrumentIdPrefix) &&
               std::none_of(config.instruments.begin(), config.instruments.end(),
                            [&](const cp::RoutingInstrument& i) { return i.entity_id == id; });
    };
    std::erase_if(config.sends, [&](const cp::RoutingSend& send) { return gone(send.from); });
    std::erase_if(config.midi_routes,
                  [&](const cp::RoutingMidiRoute& route) { return gone(route.instrument); });
    return config;
}

std::vector<cp::RoutingInsert> plugin_slots(const cp::RoutingConfig& config) {
    std::vector<cp::RoutingInsert> slots = config.inserts;
    slots.reserve(config.inserts.size() + config.instruments.size());
    for (const auto& instrument : config.instruments) {
        slots.push_back(
            cp::RoutingInsert{instrument.entity_id, instrument.entity_id, instrument.plugin_id});
    }
    return slots;
}

std::vector<std::string> midi_device_ids(const cp::RoutingConfig& config) {
    std::vector<std::string> ids;
    for (const auto& route : config.midi_routes) {
        if (route.source_kind == cp::MidiSourceKind::kDevice &&
            std::find(ids.begin(), ids.end(), route.source_id) == ids.end()) {
            ids.push_back(route.source_id);
        }
    }
    return ids;
}

}  // namespace vocroz::session
