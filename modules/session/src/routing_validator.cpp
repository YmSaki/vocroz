// SPDX-License-Identifier: AGPL-3.0-only
//
// ルーティングの構成の検証の実装。
// 「件数 → ID → 出力のチャンネル → 遅延 → センド → 挿入 → 音源 → MIDI の経路 → ループ」の順に
// 確かめ、最初の問題を返す。
// 先に ID と参照を確かめておくと、ループの検出はノードがそろったグラフだけを相手にできる。

#include "routing_validator.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "vocroz/audio_core/constants.h"
#include "vocroz/audio_core/feedback_analysis.h"
#include "vocroz/audio_core/graph_description.h"
#include "vocroz/session/routing_delay.h"

#include "session_constants.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
namespace ac = audio_core;
using cp::RoutingIssue;

/// バスと出力はステレオなので、出力 1 つがデバイスの 2 チャンネルを使う。
constexpr std::uint64_t kStereoChannels = 2;

/// メインの出力（Master の出力先）が使う先頭のチャンネル。追加の出力はここと重ねられない。
constexpr std::uint64_t kMainOutputChannel = 0;

/// グラフの中でのノードの役割。
enum class Role { kStrip, kMaster, kBus, kOutput, kDelay, kInstrument };

/// 見つかった問題。
struct Problem {
    RoutingIssue issue;
    std::optional<std::string> entity_id;
};

using Outcome = std::optional<Problem>;

Problem problem(RoutingIssue issue, const std::string& entity_id) {
    return Problem{issue, entity_id};
}

/// entity_id からノードの役割を引く表。
using NodeTable = std::map<std::string, Role, std::less<>>;

Outcome check_counts(const cp::RoutingConfig& config) {
    if (config.buses.size() > kMaxRoutingBuses || config.outputs.size() > kMaxRoutingOutputs ||
        config.sends.size() > kMaxRoutingSends || config.delays.size() > kMaxRoutingDelays ||
        config.inserts.size() > kMaxInserts || config.instruments.size() > kMaxInstruments ||
        config.midi_routes.size() > kMaxMidiRoutes) {
        return Problem{RoutingIssue::kTooManyItems, std::nullopt};
    }
    return std::nullopt;
}

/// 種類ごとの接頭辞と一意性を確かめて、ノードを表に登録する。
/// センドと挿入もノードではないが ID の一意性の対象にする（どちらも UI が entity_id
/// で操作するため）。
Outcome register_ids(const cp::RoutingConfig& config, std::span<const std::string> strip_ids,
                     NodeTable& nodes) {
    for (const auto& id : strip_ids) {
        nodes.emplace(id, Role::kStrip);
    }
    nodes.emplace(kMasterEntityId, Role::kMaster);
    std::set<std::string, std::less<>> other_ids;

    const auto add = [&](const std::string& id, std::string_view prefix,
                         std::optional<Role> role) -> Outcome {
        if (!id.starts_with(prefix) || id.size() == prefix.size()) {
            return problem(RoutingIssue::kInvalidId, id);
        }
        if (nodes.contains(id) || other_ids.contains(id)) {
            return problem(RoutingIssue::kDuplicateId, id);
        }
        if (role) {
            nodes.emplace(id, *role);
        } else {
            other_ids.insert(id);
        }
        return std::nullopt;
    };
    for (const auto& bus : config.buses) {
        if (auto p = add(bus.entity_id, kBusIdPrefix, Role::kBus)) {
            return p;
        }
    }
    for (const auto& output : config.outputs) {
        if (auto p = add(output.entity_id, kOutputIdPrefix, Role::kOutput)) {
            return p;
        }
    }
    for (const auto& delay : config.delays) {
        if (auto p = add(delay.entity_id, kDelayIdPrefix, Role::kDelay)) {
            return p;
        }
    }
    for (const auto& send : config.sends) {
        if (auto p = add(send.entity_id, kSendIdPrefix, std::nullopt)) {
            return p;
        }
    }
    for (const auto& insert : config.inserts) {
        if (auto p = add(insert.entity_id, kInsertIdPrefix, std::nullopt)) {
            return p;
        }
    }
    for (const auto& instrument : config.instruments) {
        if (auto p = add(instrument.entity_id, kInstrumentIdPrefix, Role::kInstrument)) {
            return p;
        }
    }
    for (const auto& route : config.midi_routes) {
        if (auto p = add(route.entity_id, kMidiRouteIdPrefix, std::nullopt)) {
            return p;
        }
    }
    return std::nullopt;
}

/// 追加の出力は 1 台の出力デバイスのチャンネルの組に書く。複数のデバイスへの出力は、
/// デバイスごとのクロックのずれを補正する仕組みがないので扱わない（docs/adr/0018-routing-graph.md）。
Outcome check_outputs(const cp::RoutingConfig& config) {
    std::vector<std::uint64_t> used;
    for (const auto& output : config.outputs) {
        if (output.device_channel > ac::kMaxOutputChannels - kStereoChannels) {
            return problem(RoutingIssue::kOutputChannelOutOfRange, output.entity_id);
        }
        const auto overlaps = [&output](std::uint64_t first) {
            const auto low = std::min(first, output.device_channel);
            const auto high = std::max(first, output.device_channel);
            return high - low < kStereoChannels;
        };
        if (overlaps(kMainOutputChannel) || std::any_of(used.begin(), used.end(), overlaps)) {
            return problem(RoutingIssue::kOverlappingOutputs, output.entity_id);
        }
        used.push_back(output.device_channel);
    }
    return std::nullopt;
}

Outcome check_delays(const cp::RoutingConfig& config, const NodeTable& nodes) {
    for (const auto& delay : config.delays) {
        // 遅延ノードはブロックの長さより短くできない。ループの戻りを次のブロックで読むため。
        const auto samples = delay_samples(delay.delay_ms);
        if (samples < ac::kMinFeedbackDelaySamples || samples > ac::kMaxFeedbackDelaySamples) {
            return problem(RoutingIssue::kDelayOutOfRange, delay.entity_id);
        }
    }
    std::set<std::string_view> delayed_strips;
    for (const auto& delay : config.input_delays) {
        const auto it = nodes.find(delay.strip_id);
        if (it == nodes.end() || it->second != Role::kStrip) {
            return problem(RoutingIssue::kUnknownNode, delay.strip_id);
        }
        if (!delayed_strips.insert(delay.strip_id).second) {
            return problem(RoutingIssue::kDuplicateId, delay.strip_id);
        }
        if (delay_samples(delay.delay_ms) > ac::kMaxInputDelaySamples) {
            return problem(RoutingIssue::kDelayOutOfRange, delay.strip_id);
        }
    }
    return std::nullopt;
}

[[nodiscard]] bool can_send_from(Role role) noexcept {
    switch (role) {
        case Role::kStrip:
        case Role::kMaster:
        case Role::kBus:
        case Role::kDelay:
        case Role::kInstrument:
            return true;
        case Role::kOutput:
            return false;
    }
    return false;
}

[[nodiscard]] bool can_send_to(Role role) noexcept {
    switch (role) {
        case Role::kMaster:
        case Role::kBus:
        case Role::kOutput:
        case Role::kDelay:
            return true;
        case Role::kStrip:
            // ストリップは 1 人の参加者の入力だけを処理するモノラルの段なので、入力を受けない。
        case Role::kInstrument:
            // 音源の音は VSTi が作る。VSTi は音声入力を持たないので、音源は入力を受けない。
            return false;
    }
    return false;
}

Outcome check_sends(const cp::RoutingConfig& config, const NodeTable& nodes) {
    std::set<std::pair<std::string_view, std::string_view>> pairs;
    for (const auto& send : config.sends) {
        const auto from = nodes.find(send.from);
        const auto to = nodes.find(send.to);
        if (from == nodes.end() || to == nodes.end()) {
            return problem(RoutingIssue::kUnknownNode, send.entity_id);
        }
        // ストリップから Master への結線は暗黙にあるので、書くと重複になる。
        const bool implicit = from->second == Role::kStrip && to->second == Role::kMaster;
        if (!can_send_from(from->second) || !can_send_to(to->second) || send.from == send.to ||
            implicit || !pairs.emplace(send.from, send.to).second) {
            return problem(RoutingIssue::kInvalidSend, send.entity_id);
        }
        // プリフェーダーはフェーダーのあるストリップ、バス、音源からだけ取り出せる。
        // Master のプリフェーダーは用途がなく、Master のミュートを迂回する経路になるので認めない。
        if (send.tap == cp::SendTap::kPreFader && from->second != Role::kStrip &&
            from->second != Role::kBus && from->second != Role::kInstrument) {
            return problem(RoutingIssue::kInvalidSendTap, send.entity_id);
        }
    }
    return std::nullopt;
}

/// 挿入は、ストリップ、Master、バスの処理の直後に置く。出力と遅延ノードは素通しの段なので挿さない。
[[nodiscard]] bool can_insert_into(Role role) noexcept {
    switch (role) {
        case Role::kStrip:
        case Role::kMaster:
        case Role::kBus:
            return true;
        case Role::kOutput:
        case Role::kDelay:
        // 音源への挿入は認めない。音源をバスへ流して、バスに挿せば同じことができ、VSTi の出力と
        // 挿入の入力のチャンネル数の組み合わせを確かめずに済む。
        case Role::kInstrument:
            return false;
    }
    return false;
}

Outcome check_inserts(const cp::RoutingConfig& config, const NodeTable& nodes,
                      std::span<const PluginDescription> plugins) {
    std::map<std::string_view, std::size_t> per_target;
    for (const auto& insert : config.inserts) {
        const auto target = nodes.find(insert.target);
        if (target == nodes.end() || !can_insert_into(target->second)) {
            return problem(RoutingIssue::kUnknownNode, insert.entity_id);
        }
        if (++per_target[insert.target] > kMaxInsertsPerTarget) {
            return problem(RoutingIssue::kTooManyItems, insert.entity_id);
        }
        const auto plugin = std::find_if(
            plugins.begin(), plugins.end(),
            [&](const PluginDescription& d) { return d.identifier == insert.plugin_id; });
        if (plugin == plugins.end()) {
            return problem(RoutingIssue::kUnknownPlugin, insert.entity_id);
        }
        // VSTi は音声入力を持たず、挿しても前段の音を消すだけになる。VSTi は音源に置く。
        if (plugin->is_instrument) {
            return problem(RoutingIssue::kUnsupportedPlugin, insert.entity_id);
        }
    }
    return std::nullopt;
}

Outcome check_instruments(const cp::RoutingConfig& config, const NodeTable& nodes,
                          std::span<const PluginDescription> plugins) {
    for (const auto& instrument : config.instruments) {
        const auto target = nodes.find(instrument.target);
        if (target == nodes.end() ||
            (target->second != Role::kMaster && target->second != Role::kBus)) {
            return problem(RoutingIssue::kUnknownNode, instrument.entity_id);
        }
        const auto plugin = std::find_if(
            plugins.begin(), plugins.end(),
            [&](const PluginDescription& d) { return d.identifier == instrument.plugin_id; });
        if (plugin == plugins.end()) {
            return problem(RoutingIssue::kUnknownPlugin, instrument.entity_id);
        }
        // 音声入力を持つエフェクトは MIDI で発音しないので、音源に置いても鳴らない。
        if (!plugin->is_instrument) {
            return problem(RoutingIssue::kUnsupportedPlugin, instrument.entity_id);
        }
    }
    return std::nullopt;
}

// デバイスのソースは、今つながっているかを確かめない。本番前に組んだ経路が、ケーブルの抜き差しで
// 適用できなくならないようにするため。つながっていない間はイベントが届かないだけになる。
Outcome check_midi_routes(const cp::RoutingConfig& config, const NodeTable& nodes) {
    std::set<std::tuple<cp::MidiSourceKind, std::string_view, std::string_view>> pairs;
    for (const auto& route : config.midi_routes) {
        const auto instrument = nodes.find(route.instrument);
        bool valid = instrument != nodes.end() && instrument->second == Role::kInstrument &&
                     !route.source_id.empty();
        if (valid && route.source_kind == cp::MidiSourceKind::kStrip) {
            const auto strip = nodes.find(route.source_id);
            valid = strip != nodes.end() && strip->second == Role::kStrip;
        }
        // 同じソースと音源の組を重ねると、同じイベントが 2 回届き、Note Off の後の Note On で
        // 音が戻ることがある（docs/adr/0029-midi-and-vsti.md）。
        if (!valid || !pairs.emplace(route.source_kind, route.source_id, route.instrument).second) {
            return problem(RoutingIssue::kInvalidMidiRoute, route.entity_id);
        }
    }
    return std::nullopt;
}

/// ループの検出のためだけのグラフ。フェーダーやメーターの識別子はループの判定に使わないので 0
/// にする。
struct LoopGraph {
    ac::GraphDescription description;
    std::vector<std::string> names;
};

LoopGraph build_loop_graph(const cp::RoutingConfig& config, const NodeTable& nodes) {
    LoopGraph graph;
    std::map<std::string_view, ac::NodeId> ids;
    for (const auto& [name, role] : nodes) {
        const ac::NodeId id{static_cast<std::uint32_t>(graph.names.size())};
        graph.names.push_back(name);
        ids.emplace(name, id);
        switch (role) {
            case Role::kStrip:
                graph.description.nodes.push_back(ac::NodeSpec::make_strip(id, {}, std::nullopt));
                break;
            case Role::kMaster:
            case Role::kBus:
            // 音源は入力のない段なので、ループの一部にはならない。センドの送り元として加える。
            case Role::kInstrument:
                graph.description.nodes.push_back(ac::NodeSpec::make_bus(id, {}, std::nullopt));
                break;
            case Role::kOutput:
                graph.description.nodes.push_back(ac::NodeSpec::make_output(id, std::nullopt));
                break;
            case Role::kDelay:
                graph.description.nodes.push_back(
                    ac::NodeSpec::make_delay(id, ac::kMinFeedbackDelaySamples));
                break;
        }
    }
    const auto master = ids.at(kMasterEntityId);
    for (const auto& [name, role] : nodes) {
        if (role == Role::kStrip) {
            graph.description.connections.emplace_back(ids.at(name), master);
        }
    }
    for (const auto& send : config.sends) {
        graph.description.connections.emplace_back(ids.at(send.from), ids.at(send.to));
    }
    return graph;
}

std::vector<std::string> names_of(const LoopGraph& graph, const std::vector<ac::NodeId>& ids) {
    std::vector<std::string> names;
    names.reserve(ids.size());
    for (const auto id : ids) {
        names.push_back(graph.names.at(id.value));
    }
    std::sort(names.begin(), names.end());
    return names;
}

}  // namespace

cp::RoutingCheck check_routing(const cp::RoutingConfig& config,
                               std::span<const std::string> strip_ids,
                               std::span<const PluginDescription> plugins) {
    NodeTable nodes;
    Outcome outcome = check_counts(config);
    if (!outcome) {
        outcome = register_ids(config, strip_ids, nodes);
    }
    if (!outcome) {
        outcome = check_outputs(config);
    }
    if (!outcome) {
        outcome = check_delays(config, nodes);
    }
    if (!outcome) {
        outcome = check_sends(config, nodes);
    }
    if (!outcome) {
        outcome = check_inserts(config, nodes, plugins);
    }
    if (!outcome) {
        outcome = check_instruments(config, nodes, plugins);
    }
    if (!outcome) {
        outcome = check_midi_routes(config, nodes);
    }
    cp::RoutingCheck check;
    if (outcome) {
        check.issue = outcome->issue;
        check.issue_entity_id = std::move(outcome->entity_id);
        return check;
    }

    const auto graph = build_loop_graph(config, nodes);
    const auto report = ac::analyze_feedback(graph.description);
    if (!report.all_loops_delayed()) {
        // 遅延のないループは承認しても適用できないので、そのループのノードだけを示す。
        check.looped_entity_ids = names_of(graph, report.undelayed_nodes);
        check.issue = RoutingIssue::kUndelayedLoop;
        check.issue_entity_id = check.looped_entity_ids.front();
        return check;
    }
    check.looped_entity_ids = names_of(graph, report.looped_nodes);
    check.needs_approval = report.has_loops();
    return check;
}

}  // namespace vocroz::session
