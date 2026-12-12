// SPDX-License-Identifier: AGPL-3.0-only
//
// mixer_graph_builder.h の実装。

#include "mixer_graph_builder.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "vocroz/audio_core/minus_me.h"
#include "vocroz/session/routing_delay.h"

namespace vocroz::engine {
namespace {

namespace ac = audio_core;
namespace cp = control_protocol;

/// メインの出力（Master の出力先）が書く先頭のチャンネル。
constexpr std::size_t kMainOutputChannel = 0;

/// FNV-1a（64 ビット）の定数。
constexpr std::uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

// ノードの HistoryKey を、ノードの役割（"strip" など）と entity_id から作る。
// NodeId は組み立てのたびに振り直すが、entity_id はセッションの中で同じ経路を指し続けるので、
// グラフを差し替えても手動ディレイや遅延ノードの音を引き継げる
// （docs/adr/0045-audio-history-carry-over.md）。
// 64 ビットのハッシュなので、別の経路と値が重なる確率は無視できる（数千の entity で 1e-12 未満）。
[[nodiscard]] ac::HistoryKey history_key(std::string_view role, std::string_view entity_id) {
    std::uint64_t hash = kFnvOffsetBasis;
    const auto mix = [&hash](std::string_view text) {
        for (const char c : text) {
            hash ^= static_cast<unsigned char>(c);
            hash *= kFnvPrime;
        }
    };
    mix(role);
    // 区切りを入れて、役割と entity_id の境目が違う組が同じ文字列にならないようにする。
    mix(std::string_view("\0", 1));
    mix(entity_id);
    return ac::HistoryKey{hash};
}

// spec に HistoryKey を付けて返す。
[[nodiscard]] ac::NodeSpec with_history(ac::NodeSpec spec, std::string_view role,
                                        std::string_view entity_id) {
    spec.history_key = history_key(role, entity_id);
    return spec;
}

/// ノードの識別子を振りながらグラフを組み立てる。
class GraphWriter {
public:
    ac::NodeId add(ac::NodeSpec spec) {
        spec.id = ac::NodeId{next_id_++};
        const ac::NodeId id = spec.id;
        graph_.nodes.push_back(std::move(spec));
        return id;
    }

    void connect(ac::NodeId from, ac::NodeId to, ac::SendTap tap = ac::SendTap::kPostFader,
                 std::optional<ac::FaderId> level = std::nullopt) {
        graph_.connections.emplace_back(from, to, tap, level);
    }

    ac::GraphDescription take(bool feedback_approved) {
        graph_.feedback_approved = feedback_approved;
        return std::move(graph_);
    }

private:
    ac::GraphDescription graph_;
    std::uint32_t next_id_ = 0;
};

/// センドの送り元と送り先として引ける、entity_id ごとのノード。
/// 追加の出力は、送り先として引くと出力の手前の安全リミッターになる。
using NodeTable = std::map<std::string, ac::NodeId, std::less<>>;

[[nodiscard]] ac::SendTap to_graph_tap(cp::SendTap tap) noexcept {
    switch (tap) {
        case cp::SendTap::kPostFader:
            return ac::SendTap::kPostFader;
        case cp::SendTap::kPreFader:
            return ac::SendTap::kPreFader;
    }
    return ac::SendTap::kPostFader;
}

[[nodiscard]] std::size_t input_delay_of(const cp::RoutingConfig& config,
                                         std::string_view strip_id) {
    for (const auto& delay : config.input_delays) {
        if (delay.strip_id == strip_id) {
            return session::delay_samples(delay.delay_ms);
        }
    }
    return 0;
}

[[nodiscard]] std::optional<ac::NodeId> find(const NodeTable& table, std::string_view id) {
    const auto it = table.find(id);
    if (it == table.end()) {
        return std::nullopt;
    }
    return it->second;
}

/// 挿す先 1 つの挿入をつないだ列。
struct InsertChain {
    /// 列の先頭と末尾のプラグインノード。挿入がないか、経路を切ったなら std::nullopt。
    std::optional<ac::NodeId> first;
    std::optional<ac::NodeId> last;
    /// 読み込みの済んでいない挿入があり、挿す先を通る経路を切る。
    bool cut = false;
};

// 挿す先の挿入を、構成の順にプラグインノードとして直列につなぐ。1 つでも読み込みが済んで
// いなければノードを置かずに cut を返す。一部のプラグインだけを通した音も、オペレーターが
// 意図した音ではないため。
InsertChain add_insert_chain(GraphWriter& writer, const cp::RoutingConfig& config,
                             std::string_view target,
                             std::span<const session::InsertedPlugin> plugins) {
    std::vector<const session::InsertedPlugin*> chain;
    for (const auto& insert : config.inserts) {
        if (insert.target != target) {
            continue;
        }
        const auto it = std::ranges::find_if(plugins, [&](const session::InsertedPlugin& plugin) {
            return plugin.entity_id == insert.entity_id;
        });
        if (it == plugins.end() || !it->processor) {
            return InsertChain{std::nullopt, std::nullopt, true};
        }
        chain.push_back(&*it);
    }
    InsertChain result;
    for (const auto* plugin : chain) {
        const auto node = writer.add(
            with_history(ac::NodeSpec::make_plugin(ac::NodeId{}, plugin->processor, plugin->fault),
                         "insert", plugin->entity_id));
        if (result.last) {
            writer.connect(*result.last, node);
        } else {
            result.first = node;
        }
        result.last = node;
    }
    return result;
}

/// Master かバス 1 つの、挿入とフェーダーをつないだ段。
struct BusStage {
    /// 前段（ストリップ、センド）の送り先。
    ac::NodeId input;
    /// 後段（センド、リミッター、出力、外部出力）の送り元。
    ac::NodeId output;
    /// 経路を切ったため、output がバスではなく入力のない無音の段である。
    bool cut = false;
};

// Master かバスの段を組み立てる。挿入があれば「前段 → 挿入の列 → バス → 後段」とつなぎ、
// フェーダーとミュートを挿入の後ろに置く。ミュートしたあとに、プラグインに残った残響や
// 遅延の音、無音の入力からプラグインが作る音を後段へ流さないため（初期ミュートとフェイルセーフ）。
// 前段の結線は先頭のプラグインが加算して受ける。
// 経路を切るなら、前段はバスで受けて行き止まりにし、入力のない安全リミッター（常に無音）を
// 後段の送り元にする。センドをグラフから外すと、センドのフェーダーをミュートすることになり、
// session の状態とずれるため。
BusStage add_bus_stage(GraphWriter& writer, ac::NodeId bus, const InsertChain& chain) {
    if (chain.cut) {
        return BusStage{bus, writer.add(ac::NodeSpec::make_limiter(ac::NodeId{})), true};
    }
    if (!chain.first) {
        return BusStage{bus, bus};
    }
    writer.connect(*chain.last, bus);
    return BusStage{*chain.first, bus};
}

// 子機への返送を足す。返送の候補は Master へ入る信号（ストリップ、Master へ送るバスと
// 遅延ノード）で、Master へ入るセンドのミュートと音量も含めて親機のメインのミックスと同じ
// バランスにする。Master のフェーダーとミュートは通さない。Master はハウスの出力の操作で、
// 出演者のモニターまで止めるものではないため。
// その子機の声を含む候補は add_minus_me_returns() が除く。
void add_returns(ac::GraphDescription& graph, ac::NodeId master_input,
                 const std::vector<ac::MinusMeReturn>& returns) {
    if (returns.empty()) {
        return;
    }
    // 取り出し位置とセンドレベルも渡す。送り元だけを渡すと、Master へのセンドのミュートと
    // 音量が返送に効かなくなる。
    std::vector<ac::MinusMeInput> mix_inputs;
    for (const auto& connection : graph.connections) {
        if (connection.to == master_input) {
            mix_inputs.emplace_back(connection.from, connection.tap, connection.level);
        }
    }
    // 候補と返送のノードはすべてこのグラフのものなので失敗しない。万一失敗したら返送を足さない
    // （add_minus_me_returns() は失敗したらグラフを変えない）。音の経路を増やさない側に倒す。
    (void)ac::add_minus_me_returns(graph, mix_inputs, returns);
}

// 録音タップを足す。ストリップはプリフェーダーで録り、本番中のフェーダーやミュートの操作を
// 録音に焼き込まない。Master とバスはポストフェーダー（挿入の後、リミッターの前）で録る。
// 対象が見つからないときと、対象のチャンネル数がトラックより多いときもタップは置き、
// つながずに無音を録る。ほかのトラックと長さと時間軸をそろえるため。
void add_record_taps(GraphWriter& writer, const std::vector<RecordTapAssignment>& taps,
                     const NodeTable& strips, const NodeTable& buses,
                     const std::map<std::string, std::size_t, std::less<>>& channels_of) {
    for (const auto& assignment : taps) {
        if (!assignment.track) {
            continue;
        }
        const auto tap = writer.add(ac::NodeSpec::make_record_tap(ac::NodeId{}, assignment.track));
        const std::size_t track_channels = assignment.track->channel_count();
        if (const auto strip = find(strips, assignment.source_id)) {
            const auto it = channels_of.find(assignment.source_id);
            if (it != channels_of.end() && it->second <= track_channels) {
                writer.connect(*strip, tap, ac::SendTap::kPreFader);
            }
        } else if (const auto bus = find(buses, assignment.source_id)) {
            const auto it = channels_of.find(assignment.source_id);
            if (it == channels_of.end() || it->second <= track_channels) {
                writer.connect(*bus, tap);
            }
        }
    }
}

}  // namespace

std::size_t strip_channel_count(const StripAssignment& strip, const cp::RoutingConfig& config,
                                std::span<const session::InsertedPlugin> plugins) {
    // add_insert_chain() と同じ規則: 挿す先の挿入がすべて読み込み済みなら末尾のプラグインの出力に
    // 合わせる（モノラルの声にステレオのリバーブなど）。1 つでも済んでいなければ経路を切るので、
    // 受信ストリームに合わせる。
    std::optional<std::size_t> last_output;
    for (const auto& insert : config.inserts) {
        if (insert.target != strip.strip_id) {
            continue;
        }
        const auto it = std::ranges::find_if(plugins, [&](const session::InsertedPlugin& plugin) {
            return plugin.entity_id == insert.entity_id;
        });
        if (it == plugins.end() || !it->processor) {
            last_output.reset();
            break;
        }
        last_output = it->processor->layout().output_channels;
    }
    if (last_output) {
        return *last_output;
    }
    return strip.source ? strip.source->channel_count() : 1;
}

std::string strip_midi_key(std::string_view strip_id) {
    return "strip:" + std::string(strip_id);
}

std::string device_midi_key(std::string_view device_id) {
    return "device:" + std::string(device_id);
}

BuiltMixerGraph build_mixer_graph(const MixerAssignments& assignments,
                                  std::string_view master_entity_id,
                                  const cp::RoutingConfig& config, bool feedback_approved,
                                  std::span<const session::InsertedPlugin> plugins) {
    GraphWriter writer;
    NodeTable sources_of_sends;
    NodeTable targets_of_sends;
    // 録音の対象と、メディアプレイヤーの流す先として引けるノード。
    NodeTable strip_nodes;
    NodeTable bus_outputs;
    NodeTable bus_inputs;
    std::map<std::string, std::size_t, std::less<>> channels_of;
    // 経路を切った段の、後段の送り元（入力のない無音の段）。
    std::vector<ac::NodeId> silent_stages;

    // Master と、メインの出力への暗黙の経路。安全リミッターを必ず通す。
    const auto master_chain = add_insert_chain(writer, config, master_entity_id, plugins);
    const auto master = add_bus_stage(
        writer,
        writer.add(with_history(
            ac::NodeSpec::make_bus(ac::NodeId{}, assignments.master_fader, std::nullopt), "bus",
            master_entity_id)),
        master_chain);
    const auto main_limiter = writer.add(ac::NodeSpec::make_limiter(ac::NodeId{}));
    const auto main_output = writer.add(
        ac::NodeSpec::make_output(ac::NodeId{}, assignments.master_meter, kMainOutputChannel));
    writer.connect(master.output, main_limiter);
    writer.connect(main_limiter, main_output);
    sources_of_sends.emplace(master_entity_id, master.output);
    if (master.cut) {
        silent_stages.push_back(master.output);
    }
    targets_of_sends.emplace(master_entity_id, master.input);
    bus_outputs.emplace(master_entity_id, master.output);
    bus_inputs.emplace(master_entity_id, master.input);

    // ストリップと、ストリップから Master への暗黙の結線。
    for (const auto& strip : assignments.strips) {
        // ストリップのチャンネル数は受信ストリームに合わせる。子機のステレオの入力を 1 本の
        // ストリップで左右を保ったまま Master
        // へ送るため（docs/adr/0035-client-input-expansion.md）。
        // ストリームがまだなければモノラルで置く（無音なので違いはない）。
        // 挿入があれば、末尾のプラグインの出力に合わせる（モノラルの声にステレオのリバーブなど）。
        const auto chain = add_insert_chain(writer, config, strip.strip_id, plugins);
        const std::size_t channels = strip_channel_count(strip, config, plugins);
        channels_of.emplace(strip.strip_id, channels);
        const auto node = writer.add(
            with_history(ac::NodeSpec::make_strip(ac::NodeId{}, strip.fader, strip.meter,
                                                  input_delay_of(config, strip.strip_id), channels),
                         "strip", strip.strip_id));
        if (chain.last) {
            writer.connect(*chain.last, node);
        }
        if (strip.source) {
            // 経路を切るときもソースのノードは置く。グラフはどのノードもブロックごとに処理するので、
            // 受信ストリームから取り出し続け、つないだときに古い音が溜まっていないようにする。
            const auto source = writer.add(ac::NodeSpec::make_source(ac::NodeId{}, strip.source));
            if (!chain.cut) {
                writer.connect(source, chain.first ? *chain.first : node);
            }
        }
        writer.connect(node, master.input);
        sources_of_sends.emplace(strip.strip_id, node);
        strip_nodes.emplace(strip.strip_id, node);
    }

    for (const auto& bus : config.buses) {
        const auto fader = assignments.route_faders.find(bus.entity_id);
        if (fader == assignments.route_faders.end()) {
            continue;
        }
        const auto meter = assignments.bus_meters.find(bus.entity_id);
        const auto chain = add_insert_chain(writer, config, bus.entity_id, plugins);
        const auto stage = add_bus_stage(
            writer,
            writer.add(with_history(
                ac::NodeSpec::make_bus(ac::NodeId{}, fader->second,
                                       meter == assignments.bus_meters.end()
                                           ? std::nullopt
                                           : std::optional<ac::MeterId>{meter->second}),
                "bus", bus.entity_id)),
            chain);
        sources_of_sends.emplace(bus.entity_id, stage.output);
        if (stage.cut) {
            silent_stages.push_back(stage.output);
        }
        targets_of_sends.emplace(bus.entity_id, stage.input);
        bus_outputs.emplace(bus.entity_id, stage.output);
        bus_inputs.emplace(bus.entity_id, stage.input);
    }

    // 音源: VSTi → 音源の段（フェーダー、ミュート、メーター）→ 流す先。読み込みの済んでいない
    // 音源は VSTi を置かず、段は入力のない無音にする。段から出るセンドはそのまま残す
    // （docs/adr/0056-instrument-and-midi-routing.md）。
    std::map<std::string, ac::NodeId, std::less<>> instrument_plugins;
    for (const auto& instrument : config.instruments) {
        const auto fader = assignments.route_faders.find(instrument.entity_id);
        if (fader == assignments.route_faders.end()) {
            continue;
        }
        const auto meter = assignments.bus_meters.find(instrument.entity_id);
        const auto stage = writer.add(
            with_history(ac::NodeSpec::make_bus(ac::NodeId{}, fader->second,
                                                meter == assignments.bus_meters.end()
                                                    ? std::nullopt
                                                    : std::optional<ac::MeterId>{meter->second}),
                         "instrument", instrument.entity_id));
        const auto plugin = std::ranges::find_if(plugins, [&](const session::InsertedPlugin& p) {
            return p.entity_id == instrument.entity_id;
        });
        if (plugin != plugins.end() && plugin->processor) {
            const auto node = writer.add(with_history(
                ac::NodeSpec::make_plugin(ac::NodeId{}, plugin->processor, plugin->fault),
                "instrument-plugin", instrument.entity_id));
            writer.connect(node, stage);
            instrument_plugins.emplace(instrument.entity_id, node);
        }
        // 流す先は Master かバスだけ（session が検証する）。見つからなければ流さない。
        if (const auto target = find(bus_inputs, instrument.target)) {
            writer.connect(stage, *target);
        }
        sources_of_sends.emplace(instrument.entity_id, stage);
    }

    // 追加の出力にも安全リミッターを通す。キューの返しも出演者の耳に届く出力なので、
    // メインの出力と同じく過大な音を出さない。
    for (const auto& output : config.outputs) {
        const auto limiter = writer.add(
            with_history(ac::NodeSpec::make_limiter(ac::NodeId{}), "output", output.entity_id));
        const auto node = writer.add(ac::NodeSpec::make_output(
            ac::NodeId{}, std::nullopt, static_cast<std::size_t>(output.device_channel)));
        writer.connect(limiter, node);
        targets_of_sends.emplace(output.entity_id, limiter);
    }

    for (const auto& delay : config.delays) {
        const auto node = writer.add(with_history(
            ac::NodeSpec::make_delay(ac::NodeId{}, session::delay_samples(delay.delay_ms)), "delay",
            delay.entity_id));
        sources_of_sends.emplace(delay.entity_id, node);
        targets_of_sends.emplace(delay.entity_id, node);
    }

    BuiltMixerGraph built;
    std::vector<ac::MinusMeReturn> returns;
    for (const auto& assignment : assignments.returns) {
        ac::MinusMeReturn minus_me{
            {}, assignment.sink, history_key("return", std::to_string(assignment.key))};
        for (const auto& strip_id : assignment.own_strip_ids) {
            // ストリップの削除と返送の付け替えの間の組み立てでは、なくなったストリップを指しうる。
            if (const auto node = find(sources_of_sends, strip_id)) {
                minus_me.own_inputs.push_back(*node);
            }
        }
        returns.push_back(std::move(minus_me));
    }
    for (const auto& send : config.sends) {
        const auto from = find(sources_of_sends, send.from);
        const auto to = find(targets_of_sends, send.to);
        const auto level = assignments.route_faders.find(send.entity_id);
        if (!from || !to || level == assignments.route_faders.end()) {
            built.dropped_sends.push_back(send.entity_id);
            continue;
        }
        // センドには必ずセンドレベルを付ける。新しいセンドはミュートで始まり（初期ミュート）、
        // プリフェーダーのセンドは送り元のミュートでは止まらないため。
        // 経路を切った段からのプリフェーダーのセンドは、ポストフェーダーとして無音の段から取る。
        // 無音の段はフェーダーを持たないので取り出し位置の違いはなく、プリフェーダーのまま
        // 張るとグラフの検証（プリフェーダーの送り元はストリップかバスだけ）に通らず、
        // 読み込みを待つ間のルーティング全体の適用が失敗するため。
        const auto tap = std::ranges::find(silent_stages, *from) != silent_stages.end()
                             ? ac::SendTap::kPostFader
                             : to_graph_tap(send.tap);
        writer.connect(*from, *to, tap, level->second);
    }
    // 送り出せるのは Master かバスだけ（session が検証する）。ストリップや遅延ノードは
    // 外部へ送る音の単位ではないので、万一指していてもタップを置かない。
    const auto is_bus = [&](const std::string& id) {
        return id == master_entity_id ||
               std::ranges::any_of(config.buses,
                                   [&](const cp::RoutingBus& bus) { return bus.entity_id == id; });
    };
    if (const auto& external = assignments.external_stream; external && external->sink) {
        if (const auto source = find(sources_of_sends, external->source_id);
            source && is_bus(external->source_id)) {
            // 外部の放送機器へも過大な音を送らないよう、メインの出力と同じく安全リミッターを通す。
            const auto limiter = writer.add(ac::NodeSpec::make_limiter(ac::NodeId{}));
            const auto tap =
                writer.add(ac::NodeSpec::make_stream_tap(ac::NodeId{}, external->sink));
            writer.connect(*source, limiter);
            writer.connect(limiter, tap);
        }
    }
    if (const auto& feed = assignments.video_feed; feed && feed->sink) {
        if (const auto source = find(sources_of_sends, feed->source_id);
            source && is_bus(feed->source_id)) {
            // 録画と映像の外部出力も外へ出す音なので、Master と同じ安全リミッターを通す
            // （docs/adr/0046-video-architecture.md）。
            const auto limiter = writer.add(ac::NodeSpec::make_limiter(ac::NodeId{}));
            const auto tap =
                writer.add(ac::NodeSpec::make_timed_stream_tap(ac::NodeId{}, feed->sink));
            writer.connect(*source, limiter);
            writer.connect(limiter, tap);
        }
    }
    add_record_taps(writer, assignments.record_taps, strip_nodes, bus_outputs, channels_of);
    if (const auto& player = assignments.player; player && player->track) {
        // 再生ノードは停止中も、流す先がなくても置く。シークの反映は再生ノードの処理の中で行うため。
        // 流す先は Master かバスだけ（session が検証する）。ストリップへは流さない。
        const auto node = writer.add(ac::NodeSpec::make_player(ac::NodeId{}, player->track));
        if (const auto target = find(bus_inputs, player->target_id)) {
            writer.connect(node, *target);
        }
    }
    built.graph = writer.take(feedback_approved);
    for (const auto& midi : assignments.midi_sources) {
        built.graph.midi_sources.push_back(ac::MidiSourceSpec{midi.id, midi.source});
    }
    // MIDI の経路は、ソースがグラフにあり（デバイスがつながっている、子機の MIDI
    // を受け付けている）、 音源の VSTi
    // が読み込み済みのときだけ張る。どちらかが欠けている間はイベントが届かないだけで、
    // 揃ったときの組み立て直しでつながる（docs/adr/0056-instrument-and-midi-routing.md）。
    for (const auto& route : config.midi_routes) {
        const auto key = route.source_kind == cp::MidiSourceKind::kDevice
                             ? device_midi_key(route.source_id)
                             : strip_midi_key(route.source_id);
        const auto source =
            std::ranges::find(assignments.midi_sources, key, &MidiSourceAssignment::key);
        const auto plugin = instrument_plugins.find(route.instrument);
        if (source == assignments.midi_sources.end() || plugin == instrument_plugins.end()) {
            continue;
        }
        // 検証済みの構成でも、同じキーを別の経路が指すことはない（同じソースと音源の組の重複は
        // session が拒む）。万一重なれば audio-core が拒むので、重複は張らない。
        const bool duplicate =
            std::ranges::any_of(built.graph.midi_connections, [&](const ac::MidiConnection& c) {
                return c.from == source->id && c.to == plugin->second;
            });
        if (!duplicate) {
            built.graph.midi_connections.push_back(ac::MidiConnection{source->id, plugin->second});
        }
    }
    add_returns(built.graph, master.input, returns);
    return built;
}

}  // namespace vocroz::engine
