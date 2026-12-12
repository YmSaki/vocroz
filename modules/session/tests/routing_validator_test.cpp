// SPDX-License-Identifier: AGPL-3.0-only
//
// ルーティングの構成の検証のテスト。ID、参照、つなげる組み合わせ、値の範囲、挿入、ループの判定と、
// ルーティング画面に返す理由と entity_id を確かめる。

#include "routing_validator.h"

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "session_constants.h"

namespace vocroz::session {
namespace {

namespace cp = control_protocol;
using cp::RoutingIssue;
using cp::SendTap;

const std::vector<std::string> kStrips{"ch1", "ch2"};

cp::RoutingSend send(const std::string& id, const std::string& from, const std::string& to,
                     SendTap tap = SendTap::kPostFader) {
    return cp::RoutingSend{id, from, to, tap};
}

/// キューバスにプリフェーダーで送り、追加の出力から出す構成。
cp::RoutingConfig monitor_config() {
    cp::RoutingConfig config;
    config.buses.push_back(cp::RoutingBus{"bus-cue", "返し", cp::BusKind::kCue});
    config.outputs.push_back(cp::RoutingOutput{"out-mon", "モニター", 2});
    config.sends.push_back(send("send-1", "ch1", "bus-cue", SendTap::kPreFader));
    config.sends.push_back(send("send-2", "bus-cue", "out-mon"));
    config.input_delays.push_back(cp::InputDelay{"ch2", 20.0});
    return config;
}

void expect_issue(const cp::RoutingConfig& config, RoutingIssue issue,
                  const std::optional<std::string>& entity_id) {
    const auto check = check_routing(config, kStrips);
    EXPECT_EQ(check.issue, issue);
    EXPECT_EQ(check.issue_entity_id, entity_id);
    EXPECT_FALSE(check.needs_approval);
}

TEST(RoutingValidatorTest, AcceptsAnEmptyConfig) {
    const auto check = check_routing({}, kStrips);
    EXPECT_EQ(check, cp::RoutingCheck{});
}

TEST(RoutingValidatorTest, AcceptsAPreFaderCueSendToAnExtraOutput) {
    const auto check = check_routing(monitor_config(), kStrips);
    EXPECT_EQ(check, cp::RoutingCheck{});
}

TEST(RoutingValidatorTest, RejectsIdsWithoutTheirKindPrefix) {
    auto config = monitor_config();
    config.buses[0].entity_id = "cue";
    expect_issue(config, RoutingIssue::kInvalidId, "cue");

    config = monitor_config();
    config.outputs[0].entity_id = "out-";
    expect_issue(config, RoutingIssue::kInvalidId, "out-");

    // エンジンが振る ID とは接頭辞で区別するので、ストリップと同じ形の ID も使えない。
    config = monitor_config();
    config.sends[0].entity_id = "ch3";
    expect_issue(config, RoutingIssue::kInvalidId, "ch3");
}

TEST(RoutingValidatorTest, RejectsDuplicateIds) {
    auto config = monitor_config();
    config.buses.push_back(cp::RoutingBus{"bus-cue", "返し 2", cp::BusKind::kCue});
    expect_issue(config, RoutingIssue::kDuplicateId, "bus-cue");

    config = monitor_config();
    config.sends.push_back(send("send-1", "ch2", "bus-cue"));
    expect_issue(config, RoutingIssue::kDuplicateId, "send-1");

    config = monitor_config();
    config.input_delays.push_back(cp::InputDelay{"ch2", 1.0});
    expect_issue(config, RoutingIssue::kDuplicateId, "ch2");
}

TEST(RoutingValidatorTest, RejectsMoreItemsThanTheLimit) {
    cp::RoutingConfig config;
    for (std::size_t i = 0; i <= kMaxRoutingDelays; ++i) {
        config.delays.push_back(cp::RoutingDelay{"delay-" + std::to_string(i), 100.0});
    }
    expect_issue(config, RoutingIssue::kTooManyItems, std::nullopt);
}

TEST(RoutingValidatorTest, RejectsReferencesToUnknownNodes) {
    auto config = monitor_config();
    config.sends.push_back(send("send-3", "ch9", "bus-cue"));
    expect_issue(config, RoutingIssue::kUnknownNode, "send-3");

    config = monitor_config();
    config.input_delays.push_back(cp::InputDelay{"ch9", 1.0});
    expect_issue(config, RoutingIssue::kUnknownNode, "ch9");

    // 手動ディレイはストリップにだけ掛けられる。
    config = monitor_config();
    config.input_delays.push_back(cp::InputDelay{"bus-cue", 1.0});
    expect_issue(config, RoutingIssue::kUnknownNode, "bus-cue");
}

TEST(RoutingValidatorTest, RejectsSendsThatCannotBeConnected) {
    const std::vector<cp::RoutingSend> invalid{
        send("send-9", "bus-cue", "ch1"),      // ストリップへの入力
        send("send-9", "out-mon", "bus-cue"),  // 出力からの送り
        send("send-9", "bus-cue", "bus-cue"),  // 自分自身
        send("send-9", "ch1", "master"),       // 暗黙の結線との重複
        send("send-9", "ch1", "bus-cue"),      // 同じ組の重複
    };
    for (const auto& s : invalid) {
        auto config = monitor_config();
        config.sends.push_back(s);
        SCOPED_TRACE(s.from + " -> " + s.to);
        expect_issue(config, RoutingIssue::kInvalidSend, "send-9");
    }
}

TEST(RoutingValidatorTest, RejectsPreFaderSendsFromNodesWithoutAFader) {
    auto config = monitor_config();
    config.sends.push_back(send("send-3", "master", "out-mon", SendTap::kPreFader));
    config.sends.erase(config.sends.begin() + 1);
    expect_issue(config, RoutingIssue::kInvalidSendTap, "send-3");
}

TEST(RoutingValidatorTest, RejectsDelaysOutOfRange) {
    // 遅延ノードは 1 ブロック（128 サンプル、約 2.67 ms）より短くできない。
    cp::RoutingConfig config;
    config.delays.push_back(cp::RoutingDelay{"delay-1", 2.0});
    expect_issue(config, RoutingIssue::kDelayOutOfRange, "delay-1");
    config.delays[0].delay_ms = 2.7;
    EXPECT_FALSE(check_routing(config, kStrips).issue);
    config.delays[0].delay_ms = 2000.0;
    EXPECT_FALSE(check_routing(config, kStrips).issue);

    // 手動ディレイは 1 秒まで。
    config = monitor_config();
    config.input_delays[0].delay_ms = 1000.0;
    EXPECT_FALSE(check_routing(config, kStrips).issue);
    config.input_delays[0].delay_ms = 1000.1;
    expect_issue(config, RoutingIssue::kDelayOutOfRange, "ch2");
}

TEST(RoutingValidatorTest, RejectsOutputChannelsOutOfRangeOrOverlapping) {
    auto config = monitor_config();
    config.outputs[0].device_channel = 62;
    EXPECT_FALSE(check_routing(config, kStrips).issue);
    config.outputs[0].device_channel = 63;
    expect_issue(config, RoutingIssue::kOutputChannelOutOfRange, "out-mon");

    // メインの出力はチャンネル 0 と 1 を使う。
    config.outputs[0].device_channel = 1;
    expect_issue(config, RoutingIssue::kOverlappingOutputs, "out-mon");

    config = monitor_config();
    config.outputs.push_back(cp::RoutingOutput{"out-2", "返し 2", 3});
    expect_issue(config, RoutingIssue::kOverlappingOutputs, "out-2");
    config.outputs[1].device_channel = 4;
    EXPECT_FALSE(check_routing(config, kStrips).issue);
}

TEST(RoutingValidatorTest, RejectsLoopsWithoutADelayNodeAndShowsTheirNodes) {
    cp::RoutingConfig config;
    config.buses.push_back(cp::RoutingBus{"bus-fx", "FX", cp::BusKind::kUser});
    config.sends.push_back(send("send-1", "master", "bus-fx"));
    config.sends.push_back(send("send-2", "bus-fx", "master"));
    const auto check = check_routing(config, kStrips);
    EXPECT_EQ(check.issue, RoutingIssue::kUndelayedLoop);
    EXPECT_EQ(check.looped_entity_ids, (std::vector<std::string>{"bus-fx", "master"}));
    EXPECT_EQ(check.issue_entity_id, "bus-fx");
    EXPECT_FALSE(check.needs_approval);
}

TEST(RoutingValidatorTest, LoopsThroughADelayNodeNeedApproval) {
    cp::RoutingConfig config;
    config.buses.push_back(cp::RoutingBus{"bus-fx", "FX", cp::BusKind::kUser});
    config.delays.push_back(cp::RoutingDelay{"delay-echo", 250.0});
    config.sends.push_back(send("send-1", "master", "delay-echo"));
    config.sends.push_back(send("send-2", "delay-echo", "bus-fx"));
    config.sends.push_back(send("send-3", "bus-fx", "master"));
    const auto check = check_routing(config, kStrips);
    EXPECT_FALSE(check.issue);
    EXPECT_TRUE(check.needs_approval);
    EXPECT_EQ(check.looped_entity_ids,
              (std::vector<std::string>{"bus-fx", "delay-echo", "master"}));
}

/// 挿入に使えるプラグインの一覧（エフェクト 1 つと VSTi 1 つ）。
std::vector<PluginDescription> plugins() {
    PluginDescription eq;
    eq.name = "Pro EQ";
    eq.identifier = "VST3-Pro EQ-1";
    eq.input_channels = 2;
    eq.output_channels = 2;
    PluginDescription synth;
    synth.name = "Synth";
    synth.identifier = "VST3-Synth-2";
    synth.is_instrument = true;
    synth.output_channels = 2;
    return {eq, synth};
}

/// ストリップ、Master、バスに EQ を 1 つずつ挿す構成。
cp::RoutingConfig insert_config() {
    auto config = monitor_config();
    config.inserts.push_back(cp::RoutingInsert{"fx-1", "ch1", "VST3-Pro EQ-1"});
    config.inserts.push_back(cp::RoutingInsert{"fx-2", "master", "VST3-Pro EQ-1"});
    config.inserts.push_back(cp::RoutingInsert{"fx-3", "bus-cue", "VST3-Pro EQ-1"});
    return config;
}

void expect_insert_issue(const cp::RoutingConfig& config, RoutingIssue issue,
                         const std::optional<std::string>& entity_id) {
    const auto list = plugins();
    const auto check = check_routing(config, kStrips, list);
    EXPECT_EQ(check.issue, issue);
    EXPECT_EQ(check.issue_entity_id, entity_id);
}

TEST(RoutingValidatorTest, AcceptsInsertsOnStripsMasterAndBuses) {
    const auto list = plugins();
    EXPECT_EQ(check_routing(insert_config(), kStrips, list), cp::RoutingCheck{});
}

TEST(RoutingValidatorTest, RejectsInsertIdsWithoutThePrefixOrSharedWithOtherItems) {
    auto config = insert_config();
    config.inserts[0].entity_id = "eq";
    expect_insert_issue(config, RoutingIssue::kInvalidId, "eq");

    config = insert_config();
    config.inserts[1].entity_id = "fx-1";
    expect_insert_issue(config, RoutingIssue::kDuplicateId, "fx-1");
}

TEST(RoutingValidatorTest, RejectsInsertsIntoUnknownNodesOutputsAndDelays) {
    auto config = insert_config();
    config.inserts[0].target = "ch9";
    expect_insert_issue(config, RoutingIssue::kUnknownNode, "fx-1");

    config = insert_config();
    config.inserts[0].target = "out-mon";
    expect_insert_issue(config, RoutingIssue::kUnknownNode, "fx-1");
}

TEST(RoutingValidatorTest, RejectsInsertsOfPluginsMissingFromTheCatalog) {
    auto config = insert_config();
    config.inserts[2].plugin_id = "VST3-Gone-3";
    expect_insert_issue(config, RoutingIssue::kUnknownPlugin, "fx-3");

    // 一覧がまだないときは、どの挿入も適用できない。
    const auto check = check_routing(insert_config(), kStrips);
    EXPECT_EQ(check.issue, RoutingIssue::kUnknownPlugin);
}

TEST(RoutingValidatorTest, RejectsInstrumentsAsInserts) {
    auto config = insert_config();
    config.inserts[1].plugin_id = "VST3-Synth-2";
    expect_insert_issue(config, RoutingIssue::kUnsupportedPlugin, "fx-2");
}

TEST(RoutingValidatorTest, RejectsMoreInsertsThanTheLimits) {
    cp::RoutingConfig config;
    for (std::size_t i = 0; i <= kMaxInsertsPerTarget; ++i) {
        config.inserts.push_back(
            cp::RoutingInsert{"fx-" + std::to_string(i), "ch1", "VST3-Pro EQ-1"});
    }
    expect_insert_issue(config, RoutingIssue::kTooManyItems,
                        "fx-" + std::to_string(kMaxInsertsPerTarget));

    config.inserts.clear();
    for (std::size_t i = 0; i <= kMaxInserts; ++i) {
        config.inserts.push_back(
            cp::RoutingInsert{"fx-" + std::to_string(i), "master", "VST3-Pro EQ-1"});
    }
    expect_insert_issue(config, RoutingIssue::kTooManyItems, std::nullopt);
}

// --- 音源と MIDI の経路（docs/adr/0056-instrument-and-midi-routing.md） ---

/// キューバスへ流す音源に、MIDI デバイスと子機（ch1）の MIDI をつなぎ、音源から Master へ
/// プリフェーダーで送る構成。
cp::RoutingConfig instrument_config() {
    auto config = monitor_config();
    config.instruments.push_back(cp::RoutingInstrument{"inst-1", "", "VST3-Synth-2", "bus-cue"});
    config.midi_routes.push_back(
        cp::RoutingMidiRoute{"midi-1", cp::MidiSourceKind::kDevice, "port-a", "inst-1"});
    config.midi_routes.push_back(
        cp::RoutingMidiRoute{"midi-2", cp::MidiSourceKind::kStrip, "ch1", "inst-1"});
    config.sends.push_back(send("send-3", "inst-1", "master", SendTap::kPreFader));
    return config;
}

TEST(RoutingValidatorTest, AcceptsAnInstrumentPlayedFromADeviceAndAClient) {
    const auto list = plugins();
    EXPECT_EQ(check_routing(instrument_config(), kStrips, list), cp::RoutingCheck{});
}

TEST(RoutingValidatorTest, RejectsInstrumentsWithoutAnInstrumentPluginOrTarget) {
    auto config = instrument_config();
    config.instruments[0].plugin_id = "VST3-Pro EQ-1";
    expect_insert_issue(config, RoutingIssue::kUnsupportedPlugin, "inst-1");

    config = instrument_config();
    config.instruments[0].plugin_id = "VST3-Gone-3";
    expect_insert_issue(config, RoutingIssue::kUnknownPlugin, "inst-1");

    // 流す先は Master かバスだけ。出力やストリップへは流さない。
    config = instrument_config();
    config.instruments[0].target = "out-mon";
    expect_insert_issue(config, RoutingIssue::kUnknownNode, "inst-1");
    config.instruments[0].target = "ch1";
    expect_insert_issue(config, RoutingIssue::kUnknownNode, "inst-1");

    config = instrument_config();
    config.instruments[0].entity_id = "synth";
    expect_insert_issue(config, RoutingIssue::kInvalidId, "synth");
}

TEST(RoutingValidatorTest, InstrumentsTakeNoAudioInputAndNoInserts) {
    auto config = instrument_config();
    config.sends.push_back(send("send-4", "bus-cue", "inst-1"));
    expect_insert_issue(config, RoutingIssue::kInvalidSend, "send-4");

    config = instrument_config();
    config.inserts.push_back(cp::RoutingInsert{"fx-1", "inst-1", "VST3-Pro EQ-1"});
    expect_insert_issue(config, RoutingIssue::kUnknownNode, "fx-1");
}

TEST(RoutingValidatorTest, RejectsInvalidMidiRoutes) {
    // 送り先が音源でない。
    auto config = instrument_config();
    config.midi_routes[0].instrument = "bus-cue";
    expect_insert_issue(config, RoutingIssue::kInvalidMidiRoute, "midi-1");

    // ないストリップの MIDI。
    config = instrument_config();
    config.midi_routes[1].source_id = "ch9";
    expect_insert_issue(config, RoutingIssue::kInvalidMidiRoute, "midi-2");

    // 同じソースと音源の組の重複。同じイベントが 2 回届くため。
    config = instrument_config();
    config.midi_routes.push_back(
        cp::RoutingMidiRoute{"midi-3", cp::MidiSourceKind::kDevice, "port-a", "inst-1"});
    expect_insert_issue(config, RoutingIssue::kInvalidMidiRoute, "midi-3");

    config = instrument_config();
    config.midi_routes[0].entity_id = "route-1";
    expect_insert_issue(config, RoutingIssue::kInvalidId, "route-1");
}

TEST(RoutingValidatorTest, AcceptsDeviceRoutesWhetherOrNotTheDeviceIsConnected) {
    // デバイスの接続は検証しない。どの ID でも、空でなければ通す。
    auto config = instrument_config();
    config.midi_routes[0].source_id = "port-unplugged";
    const auto list = plugins();
    EXPECT_FALSE(check_routing(config, kStrips, list).issue);
}

TEST(RoutingValidatorTest, RejectsMoreInstrumentsAndMidiRoutesThanTheLimits) {
    cp::RoutingConfig config;
    for (std::size_t i = 0; i <= kMaxInstruments; ++i) {
        config.instruments.push_back(
            cp::RoutingInstrument{"inst-" + std::to_string(i), "", "VST3-Synth-2", "master"});
    }
    expect_insert_issue(config, RoutingIssue::kTooManyItems, std::nullopt);

    config = instrument_config();
    for (std::size_t i = 0; i <= kMaxMidiRoutes; ++i) {
        config.midi_routes.push_back(cp::RoutingMidiRoute{"midi-x" + std::to_string(i),
                                                          cp::MidiSourceKind::kDevice,
                                                          std::to_string(i), "inst-1"});
    }
    expect_insert_issue(config, RoutingIssue::kTooManyItems, std::nullopt);
}

}  // namespace
}  // namespace vocroz::session
