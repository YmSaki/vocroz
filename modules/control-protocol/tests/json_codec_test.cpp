// SPDX-License-Identifier: AGPL-3.0-only
//
// json_codec.h
// の単体テスト。信頼境界として不正な入力を拒否すること、範囲の境界の値を受け付けること、
// エンコードが JSON で表せない値を安全に扱うことを確かめる。全メッセージの往復は
// json_codec_examples_test.cpp。

#include "vocroz/control_protocol/json_codec.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <variant>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "vocroz/control_protocol/constants.h"

namespace vocroz::control_protocol {
namespace {

/// 正しい set_channel_mute。テストごとに 1 か所だけ壊して使う。
nlohmann::json valid_mute() {
    return {{"type", "set_channel_mute"},
            {"request_id", "r1"},
            {"entity_id", "ch1"},
            {"expected_revision", 3},
            {"muted", true}};
}

/// 正しい set_gain。
nlohmann::json valid_gain() {
    return {{"type", "set_gain"},
            {"entity_id", "ch1"},
            {"seq", 1},
            {"gain_db", 0.0},
            {"origin", "m-1"}};
}

DecodeError ui_error(const std::string& text) {
    const auto result = decode_ui_to_engine(text);
    EXPECT_FALSE(result) << text;
    return result ? DecodeError{} : result.error();
}

DecodeError ui_error(const nlohmann::json& value) {
    return ui_error(value.dump());
}

DecodeError engine_error(const nlohmann::json& value) {
    const auto result = decode_engine_to_ui(value.dump());
    EXPECT_FALSE(result) << value.dump();
    return result ? DecodeError{} : result.error();
}

TEST(JsonCodecTest, DecodesDiscreteCommand) {
    const auto result = decode_ui_to_engine(valid_mute().dump());
    ASSERT_TRUE(result);
    const auto* command = std::get_if<DiscreteCommand>(&result.value());
    ASSERT_NE(command, nullptr);
    EXPECT_EQ(*command, (DiscreteCommand{"r1", "ch1", 3, SetChannelMute{true}}));
}

TEST(JsonCodecTest, DecodesRevokeInviteWithoutBodyFields) {
    const nlohmann::json message{{"type", "revoke_invite"},
                                 {"request_id", "r5"},
                                 {"entity_id", "session"},
                                 {"expected_revision", 7}};
    const auto result = decode_ui_to_engine(message.dump());
    ASSERT_TRUE(result);
    const auto* command = std::get_if<DiscreteCommand>(&result.value());
    ASSERT_NE(command, nullptr);
    EXPECT_EQ(*command, (DiscreteCommand{"r5", "session", 7, RevokeInvite{}}));
    EXPECT_EQ(nlohmann::json::parse(encode_ui_to_engine(*command)), message);

    // 本体を持たないコマンドなので、余分なフィールドは未知として拒否する。
    auto with_code = message;
    with_code["invite"] = "ABCDE12345";
    EXPECT_EQ(ui_error(with_code), (DecodeError{DecodeErrorCode::kUnknownField, "invite"}));
}

TEST(JsonCodecTest, DecodesNullGainAsNegativeInfinity) {
    auto message = valid_gain();
    message["gain_db"] = nullptr;
    const auto result = decode_ui_to_engine(message.dump());
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<SetGain>(result.value()), (SetGain{"ch1", 1, std::nullopt, "m-1"}));
}

TEST(JsonCodecTest, RejectsGainWithoutOrigin) {
    // origin がなければ、開き直した画面の seq を前の画面と区別できないので受け付けない。
    auto message = valid_gain();
    message.erase("origin");
    EXPECT_EQ(ui_error(message).field, "origin");
    message["origin"] = "";
    EXPECT_EQ(ui_error(message).field, "origin");
}

TEST(JsonCodecTest, RejectsMalformedJson) {
    EXPECT_EQ(ui_error(std::string{R"({"type":"hello")"}).code, DecodeErrorCode::kMalformedJson);
    EXPECT_EQ(ui_error(std::string{""}).code, DecodeErrorCode::kMalformedJson);
    // 2 つの JSON の値を続けたもの。
    EXPECT_EQ(ui_error(std::string{R"({"type":"hello"}{})"}).code, DecodeErrorCode::kMalformedJson);
}

TEST(JsonCodecTest, RejectsInvalidUtf8) {
    const std::string text =
        "{\"type\":\"join\",\"request_id\":\"r1\",\"entity_id\":\"client\","
        "\"expected_revision\":1,\"invite\":\"\xff\xfe\"}";
    EXPECT_EQ(ui_error(text).code, DecodeErrorCode::kMalformedJson);
}

TEST(JsonCodecTest, RejectsMessageLargerThanLimit) {
    auto message = valid_mute();
    message["padding"] = std::string(kMaxMessageBytes, 'x');
    EXPECT_EQ(ui_error(message).code, DecodeErrorCode::kTooLarge);
}

TEST(JsonCodecTest, RejectsNonObjectMessage) {
    EXPECT_EQ(ui_error(std::string{R"(["hello"])"}).code, DecodeErrorCode::kNotObject);
    EXPECT_EQ(ui_error(std::string{R"("hello")"}).code, DecodeErrorCode::kNotObject);
    EXPECT_EQ(ui_error(std::string{"null"}).code, DecodeErrorCode::kNotObject);
}

TEST(JsonCodecTest, RejectsDeeplyNestedInputWithoutCrashing) {
    const std::string text = std::string(10000, '[') + std::string(10000, ']');
    EXPECT_EQ(ui_error(text).code, DecodeErrorCode::kNotObject);
}

TEST(JsonCodecTest, RejectsUnknownOrMissingType) {
    auto unknown = valid_mute();
    unknown["type"] = "format_disk";
    EXPECT_EQ(ui_error(unknown), (DecodeError{DecodeErrorCode::kUnknownType, "type"}));

    // エンジンから UI への種別は、UI からエンジンへのメッセージとしては未知。
    auto wrong_direction =
        nlohmann::json{{"type", "ack"}, {"request_id", "r1"}, {"applied_revision", 1}};
    EXPECT_EQ(ui_error(wrong_direction).code, DecodeErrorCode::kUnknownType);

    auto missing = valid_mute();
    missing.erase("type");
    EXPECT_EQ(ui_error(missing), (DecodeError{DecodeErrorCode::kMissingField, "type"}));

    auto not_string = valid_mute();
    not_string["type"] = 1;
    EXPECT_EQ(ui_error(not_string), (DecodeError{DecodeErrorCode::kWrongType, "type"}));

    // 大文字と小文字は区別する。
    auto upper = valid_mute();
    upper["type"] = "SET_CHANNEL_MUTE";
    EXPECT_EQ(ui_error(upper).code, DecodeErrorCode::kOutOfRange);
}

TEST(JsonCodecTest, RejectsMissingField) {
    for (const char* field : {"request_id", "entity_id", "expected_revision", "muted"}) {
        auto message = valid_mute();
        message.erase(field);
        EXPECT_EQ(ui_error(message), (DecodeError{DecodeErrorCode::kMissingField, field}));
    }
    // null を取りうるフィールドも省略はできない（UI の型では必須のフィールドなので）。
    auto gain = valid_gain();
    gain.erase("gain_db");
    EXPECT_EQ(ui_error(gain), (DecodeError{DecodeErrorCode::kMissingField, "gain_db"}));
}

TEST(JsonCodecTest, RejectsFieldOfWrongType) {
    auto muted = valid_mute();
    muted["muted"] = "true";
    EXPECT_EQ(ui_error(muted), (DecodeError{DecodeErrorCode::kWrongType, "muted"}));

    auto muted_number = valid_mute();
    muted_number["muted"] = 1;
    EXPECT_EQ(ui_error(muted_number).code, DecodeErrorCode::kWrongType);

    auto revision = valid_mute();
    revision["expected_revision"] = "3";
    EXPECT_EQ(ui_error(revision), (DecodeError{DecodeErrorCode::kWrongType, "expected_revision"}));

    auto fractional = valid_mute();
    fractional["expected_revision"] = 1.5;
    EXPECT_EQ(ui_error(fractional).code, DecodeErrorCode::kWrongType);

    auto entity = valid_mute();
    entity["entity_id"] = nullptr;
    EXPECT_EQ(ui_error(entity), (DecodeError{DecodeErrorCode::kWrongType, "entity_id"}));

    auto gain = valid_gain();
    gain["gain_db"] = "-6";
    EXPECT_EQ(ui_error(gain), (DecodeError{DecodeErrorCode::kWrongType, "gain_db"}));
}

TEST(JsonCodecTest, RejectsUnknownField) {
    auto message = valid_mute();
    message["force"] = true;
    EXPECT_EQ(ui_error(message), (DecodeError{DecodeErrorCode::kUnknownField, "force"}));

    // 種別に属さないフィールド（ミュートに gain_db）も未知として扱う。
    auto other_type_field = valid_mute();
    other_type_field["gain_db"] = 0.0;
    EXPECT_EQ(ui_error(other_type_field).code, DecodeErrorCode::kUnknownField);

    // 連続値のコマンドには expected_revision がない。
    auto gain = valid_gain();
    gain["expected_revision"] = 1;
    EXPECT_EQ(ui_error(gain).code, DecodeErrorCode::kUnknownField);
}

TEST(JsonCodecTest, RejectsCounterOutOfRange) {
    auto negative = valid_mute();
    negative["expected_revision"] = -1;
    EXPECT_EQ(ui_error(negative), (DecodeError{DecodeErrorCode::kOutOfRange, "expected_revision"}));

    auto too_large = valid_gain();
    too_large["seq"] = kMaxCounter + 1;
    EXPECT_EQ(ui_error(too_large), (DecodeError{DecodeErrorCode::kOutOfRange, "seq"}));

    auto max = valid_gain();
    max["seq"] = kMaxCounter;
    EXPECT_TRUE(decode_ui_to_engine(max.dump()));
}

TEST(JsonCodecTest, RejectsGainOutOfRange) {
    for (const double db : {kMaxGainDb + 0.01, kMinFiniteGainDb - 0.01, 1e308, -1e308}) {
        auto message = valid_gain();
        message["gain_db"] = db;
        EXPECT_EQ(ui_error(message), (DecodeError{DecodeErrorCode::kOutOfRange, "gain_db"})) << db;
    }
    // 1e400 は double で表せず、パーサーが無限大として読むので、範囲外として拒否する。
    const std::string overflow =
        R"({"type":"set_gain","entity_id":"ch1","seq":1,"gain_db":1e400,"origin":"m-1"})";
    const auto result = decode_ui_to_engine(overflow);
    EXPECT_FALSE(result);
}

TEST(JsonCodecTest, AcceptsGainAtBoundariesAndAsInteger) {
    for (const auto& db : {nlohmann::json(kMinFiniteGainDb), nlohmann::json(kMaxGainDb),
                           nlohmann::json(-6), nlohmann::json(0)}) {
        auto message = valid_gain();
        message["gain_db"] = db;
        const auto result = decode_ui_to_engine(message.dump());
        ASSERT_TRUE(result) << db;
        EXPECT_EQ(std::get<SetGain>(result.value()).gain_db, db.get<double>());
    }
}

TEST(JsonCodecTest, RejectsInvalidIdentifiers) {
    for (const std::string& id : std::vector<std::string>{"", std::string(65, 'a'), "ch 1", "ch1\n",
                                                          "チャンネル", "ch/1"}) {
        auto message = valid_mute();
        message["entity_id"] = id;
        EXPECT_EQ(ui_error(message), (DecodeError{DecodeErrorCode::kOutOfRange, "entity_id"}))
            << id;
    }
    auto request = valid_mute();
    request["request_id"] = "";
    EXPECT_EQ(ui_error(request), (DecodeError{DecodeErrorCode::kOutOfRange, "request_id"}));

    // 英数字と _ - . : は使える。64 バイトちょうども使える。
    for (const std::string& id : std::vector<std::string>{"ch-1_a.b:c", std::string(64, 'a')}) {
        auto message = valid_mute();
        message["entity_id"] = id;
        EXPECT_TRUE(decode_ui_to_engine(message.dump())) << id;
    }
}

TEST(JsonCodecTest, RejectsInviteAndDeviceIdOutOfRange) {
    const nlohmann::json join = {{"type", "join"},
                                 {"request_id", "r1"},
                                 {"entity_id", "client"},
                                 {"expected_revision", 1},
                                 {"invite", ""}};
    EXPECT_EQ(ui_error(join), (DecodeError{DecodeErrorCode::kOutOfRange, "invite"}));
    auto long_invite = join;
    long_invite["invite"] = std::string(2049, 'a');
    EXPECT_EQ(ui_error(long_invite).code, DecodeErrorCode::kOutOfRange);

    const nlohmann::json select = {{"type", "select_input"},
                                   {"request_id", "r1"},
                                   {"entity_id", "client"},
                                   {"expected_revision", 1},
                                   {"device_id", ""}};
    EXPECT_EQ(ui_error(select), (DecodeError{DecodeErrorCode::kOutOfRange, "device_id"}));

    auto select_output = select;
    select_output["type"] = "select_output";
    select_output["entity_id"] = "session";
    EXPECT_EQ(ui_error(select_output), (DecodeError{DecodeErrorCode::kOutOfRange, "device_id"}));
}

TEST(JsonCodecTest, RejectsInputChannelsOtherThanMonoOrStereo) {
    nlohmann::json command = {{"type", "set_input_channels"},
                              {"request_id", "r1"},
                              {"entity_id", "client"},
                              {"expected_revision", 1},
                              {"channels", 0}};
    EXPECT_EQ(ui_error(command), (DecodeError{DecodeErrorCode::kOutOfRange, "channels"}));
    command["channels"] = 3;
    EXPECT_EQ(ui_error(command), (DecodeError{DecodeErrorCode::kOutOfRange, "channels"}));
}

TEST(JsonCodecTest, DecodesSelectOutputWithNullAsNoOutput) {
    const auto decoded = decode_ui_to_engine(R"({"type":"select_output","request_id":"r1",
        "entity_id":"session","expected_revision":2,"device_id":null})");
    ASSERT_TRUE(decoded);
    const auto& command = std::get<DiscreteCommand>(decoded.value());
    EXPECT_EQ(std::get<SelectOutput>(command.body).device_id, std::nullopt);
}

TEST(JsonCodecTest, RejectsInvalidEngineMessages) {
    // ストリップの状態に PENDING は来ない。入れ子のフィールドはドットでつないで示す。
    nlohmann::json channel = {{"entity_id", "ch1"},      {"revision", 1},
                              {"participant_id", "p1"},  {"name", "Vo"},
                              {"short_id", "#01"},       {"connection_state", "PENDING"},
                              {"signal_state", nullptr}, {"send_muted", true},
                              {"channel_muted", true},   {"gain_db", 0.0},
                              {"error_code", nullptr},   {"source_kind", "MICROPHONE"},
                              {"channel_count", 1},      {"source_number", 1},
                              {"return_muted", true}};
    EXPECT_EQ(engine_error({{"type", "channel_updated"}, {"channel", channel}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "channel.connection_state"}));

    // 入力のチャンネル数はモノラルかステレオだけ。
    channel["connection_state"] = "CONNECTED";
    channel["channel_count"] = 3;
    EXPECT_EQ(engine_error({{"type", "channel_updated"}, {"channel", channel}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "channel.channel_count"}));
    channel["channel_count"] = 1;
    channel["source_number"] = 0;
    EXPECT_EQ(engine_error({{"type", "channel_updated"}, {"channel", channel}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "channel.source_number"}));
    channel["source_number"] = 1;

    channel["connection_state"] = "CONNECTED";
    channel["signal_state"] = "LIVE";  // v1.1 以前の旧名称は受け付けない
    EXPECT_EQ(engine_error({{"type", "channel_updated"}, {"channel", channel}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "channel.signal_state"}));

    channel["signal_state"] = "RECEIVING";
    channel["volume"] = 1;
    EXPECT_EQ(engine_error({{"type", "channel_updated"}, {"channel", channel}}),
              (DecodeError{DecodeErrorCode::kUnknownField, "channel.volume"}));

    EXPECT_EQ(engine_error({{"type", "meters"}, {"levels", {{"ch1", "loud"}}}}),
              (DecodeError{DecodeErrorCode::kWrongType, "levels"}));
    EXPECT_EQ(engine_error({{"type", "meters"}, {"levels", nlohmann::json::array()}}),
              (DecodeError{DecodeErrorCode::kWrongType, "levels"}));
    EXPECT_EQ(engine_error({{"type", "notice"},
                            {"severity", "info"},
                            {"code", "join_request"},
                            {"params", {{"name", 1}}}}),
              (DecodeError{DecodeErrorCode::kWrongType, "params"}));
    EXPECT_EQ(engine_error({{"type", "notice"},
                            {"severity", "info"},
                            {"code", "Join Request"},
                            {"params", nlohmann::json::object()}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "code"}));
    // 渡された招待は空にできず、招待の上限を超えるものは読まない。
    EXPECT_EQ(engine_error({{"type", "invite_received"}, {"invite", ""}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "invite"}));
    EXPECT_EQ(engine_error(
                  {{"type", "invite_received"}, {"invite", std::string(kMaxInviteBytes + 1, 'a')}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "invite"}));
    // 映像のプロセスの状態は定義した 4 つだけ。
    EXPECT_EQ(engine_error({{"type", "video_process_updated"}, {"state", "CRASHED"}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "state"}));
    EXPECT_EQ(engine_error({{"type", "video_process_updated"}}),
              (DecodeError{DecodeErrorCode::kMissingField, "state"}));
    // 録画の結果は定義したものだけ。
    EXPECT_EQ(engine_error({{"type", "video_recorder_updated"},
                            {"recorder",
                             {{"entity_id", "video_recorder"},
                              {"revision", 1},
                              {"state", "STOPPED"},
                              {"take", nullptr},
                              {"last_result", "EXPLODED"}}}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "recorder.last_result"}));
    EXPECT_EQ(engine_error({{"type", "pending_updated"}, {"pending", {1}}}),
              (DecodeError{DecodeErrorCode::kNotObject, "pending"}));
    EXPECT_EQ(
        engine_error({{"type", "set_gain"}, {"entity_id", "ch1"}, {"seq", 1}, {"gain_db", 0}}),
        (DecodeError{DecodeErrorCode::kUnknownType, "type"}));
}

/// 正しい stage_routing。テストごとに config の 1 か所だけ壊して使う。
nlohmann::json valid_stage_routing() {
    return {
        {"type", "stage_routing"},
        {"request_id", "r1"},
        {"entity_id", "routing"},
        {"expected_revision", 1},
        {"config",
         {{"buses", {{{"entity_id", "bus-cue"}, {"name", "返し"}, {"kind", "CUE"}}}},
          {"outputs", nlohmann::json::array()},
          {"sends",
           {{{"entity_id", "send-1"}, {"from", "ch1"}, {"to", "bus-cue"}, {"tap", "PRE_FADER"}}}},
          {"delays", {{{"entity_id", "delay-1"}, {"delay_ms", 100.0}}}},
          {"input_delays", {{{"strip_id", "ch1"}, {"delay_ms", 0}}}},
          {"inserts", {{{"entity_id", "fx-1"}, {"target", "ch1"}, {"plugin_id", "VST3-EQ-1-2"}}}},
          {"instruments",
           {{{"entity_id", "inst-1"},
             {"name", ""},
             {"plugin_id", "VST3-Synth-1-2"},
             {"target", "master"}}}},
          {"midi_routes",
           {{{"entity_id", "midi-1"},
             {"source_kind", "STRIP"},
             {"source_id", "ch1"},
             {"instrument", "inst-1"}}}}}}};
}

TEST(JsonCodecTest, DecodesStageRouting) {
    const auto result = decode_ui_to_engine(valid_stage_routing().dump());
    ASSERT_TRUE(result) << result.error().field;
    const auto& command = std::get<DiscreteCommand>(result.value());
    const auto& config = std::get<StageRouting>(command.body).config;
    ASSERT_EQ(config.sends.size(), 1U);
    EXPECT_EQ(config.sends[0], (RoutingSend{"send-1", "ch1", "bus-cue", SendTap::kPreFader}));
    EXPECT_EQ(config.buses[0].kind, BusKind::kCue);
    EXPECT_EQ(config.delays[0].delay_ms, 100.0);
    ASSERT_EQ(config.inserts.size(), 1U);
    EXPECT_EQ(config.inserts[0], (RoutingInsert{"fx-1", "ch1", "VST3-EQ-1-2"}));
    ASSERT_EQ(config.instruments.size(), 1U);
    EXPECT_EQ(config.instruments[0], (RoutingInstrument{"inst-1", "", "VST3-Synth-1-2", "master"}));
    ASSERT_EQ(config.midi_routes.size(), 1U);
    EXPECT_EQ(config.midi_routes[0],
              (RoutingMidiRoute{"midi-1", MidiSourceKind::kStrip, "ch1", "inst-1"}));
}

TEST(JsonCodecTest, RejectsInvalidRoutingConfig) {
    auto message = valid_stage_routing();
    message["config"]["delays"][0]["delay_ms"] = kMaxRoutingDelayMs + 1;
    EXPECT_EQ(ui_error(message),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.delays.delay_ms"}));

    message = valid_stage_routing();
    message["config"]["input_delays"][0]["delay_ms"] = -1;
    EXPECT_EQ(ui_error(message),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.input_delays.delay_ms"}));

    message = valid_stage_routing();
    message["config"]["inserts"][0]["plugin_id"] = "";
    EXPECT_EQ(ui_error(message),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.inserts.plugin_id"}));

    message = valid_stage_routing();
    message["config"].erase("inserts");
    EXPECT_EQ(ui_error(message), (DecodeError{DecodeErrorCode::kMissingField, "config.inserts"}));

    message = valid_stage_routing();
    message["config"]["midi_routes"][0]["source_kind"] = "NETWORK";
    EXPECT_EQ(ui_error(message).field, "config.midi_routes.source_kind");

    message = valid_stage_routing();
    message["config"]["midi_routes"][0]["source_id"] = std::string(kMaxMidiDeviceIdBytes + 1, 'a');
    EXPECT_EQ(ui_error(message),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.midi_routes.source_id"}));

    message = valid_stage_routing();
    message["config"].erase("instruments");
    EXPECT_EQ(ui_error(message),
              (DecodeError{DecodeErrorCode::kMissingField, "config.instruments"}));

    message = valid_stage_routing();
    message["config"]["sends"][0]["tap"] = "pre";
    EXPECT_EQ(ui_error(message), (DecodeError{DecodeErrorCode::kOutOfRange, "config.sends.tap"}));

    message = valid_stage_routing();
    message["config"]["sends"][0]["level"] = 0;
    EXPECT_EQ(ui_error(message),
              (DecodeError{DecodeErrorCode::kUnknownField, "config.sends.level"}));

    message = valid_stage_routing();
    message["config"]["buses"][0]["entity_id"] = "bus cue";
    EXPECT_EQ(ui_error(message),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.buses.entity_id"}));

    message = valid_stage_routing();
    message["config"].erase("outputs");
    EXPECT_EQ(ui_error(message), (DecodeError{DecodeErrorCode::kMissingField, "config.outputs"}));

    message = valid_stage_routing();
    message["config"]["outputs"] = {
        {{"entity_id", "out-1"}, {"name", "Mon"}, {"device_channel", -2}}};
    EXPECT_EQ(ui_error(message),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.outputs.device_channel"}));
}

TEST(JsonCodecTest, RoundTripsRoutingWithoutStagedConfig) {
    RoutingInfo routing;
    routing.entity_id = "routing";
    routing.revision = 2;
    routing.levels.push_back(RouteLevel{"bus-1", 1, std::nullopt, true});
    const EngineToUiMessage message = RoutingUpdated{routing};
    const auto json = nlohmann::json::parse(encode_engine_to_ui(message));
    EXPECT_TRUE(json["routing"]["staged"].is_null());
    EXPECT_TRUE(json["routing"]["levels"][0]["gain_db"].is_null());
    const auto decoded = decode_engine_to_ui(json.dump());
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value(), message);
}

TEST(JsonCodecTest, RejectsInvalidRoutingCheck) {
    nlohmann::json routing = {
        {"entity_id", "routing"},
        {"revision", 1},
        {"applied",
         {{"buses", nlohmann::json::array()},
          {"outputs", nlohmann::json::array()},
          {"sends", nlohmann::json::array()},
          {"delays", nlohmann::json::array()},
          {"input_delays", nlohmann::json::array()},
          {"inserts", nlohmann::json::array()},
          {"instruments", nlohmann::json::array()},
          {"midi_routes", nlohmann::json::array()}}},
        {"feedback_approved", false},
        {"levels", nlohmann::json::array()},
    };
    routing["staged"] = {{"config", routing["applied"]},
                         {"check",
                          {{"issue", "LOOP"},
                           {"issue_entity_id", nullptr},
                           {"looped_entity_ids", nlohmann::json::array()},
                           {"needs_approval", false}}}};
    EXPECT_EQ(engine_error({{"type", "routing_updated"}, {"routing", routing}}),
              (DecodeError{DecodeErrorCode::kOutOfRange, "routing.staged.check.issue"}));

    routing["staged"]["check"]["issue"] = nullptr;
    routing["staged"]["check"]["looped_entity_ids"] = {1};
    EXPECT_EQ(engine_error({{"type", "routing_updated"}, {"routing", routing}}),
              (DecodeError{DecodeErrorCode::kWrongType, "routing.staged.check.looped_entity_ids"}));
}

TEST(JsonCodecTest, EncodesNegativeInfinityAndNonFiniteValuesAsNull) {
    const auto gain =
        nlohmann::json::parse(encode_ui_to_engine(SetGain{"ch1", 2, std::nullopt, "m-1"}));
    EXPECT_TRUE(gain.at("gain_db").is_null());

    const Meters meters{{{"ch1", std::numeric_limits<double>::quiet_NaN()},
                         {"ch2", -std::numeric_limits<double>::infinity()},
                         {"ch3", std::nullopt}}};
    const auto encoded = nlohmann::json::parse(encode_engine_to_ui(meters));
    for (const char* id : {"ch1", "ch2", "ch3"}) {
        EXPECT_TRUE(encoded.at("levels").at(id).is_null()) << id;
    }
}

TEST(JsonCodecTest, EncodesInvalidUtf8TextWithReplacementCharacter) {
    // ネットワーク由来の参加者名が UTF-8 として不正でも、例外を出さずにエンコードする。
    PendingUpdated event;
    event.pending.push_back(PendingParticipant{"pending1", 1, "Vo\xff", "#01"});
    const auto text = encode_engine_to_ui(event);
    const auto decoded = decode_engine_to_ui(text);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(std::get<PendingUpdated>(decoded.value()).pending.at(0).name, "Vo\xEF\xBF\xBD");
}

TEST(JsonCodecTest, RejectsLatencyTargetOutOfRange) {
    for (const double ms : {kMinLatencyTargetMs - 1.0, kMaxLatencyTargetMs + 1.0}) {
        const nlohmann::json message = {{"type", "set_latency_target"},
                                        {"request_id", "r1"},
                                        {"entity_id", "session"},
                                        {"expected_revision", 1},
                                        {"target_ms", ms}};
        EXPECT_EQ(ui_error(message), (DecodeError{DecodeErrorCode::kOutOfRange, "target_ms"}))
            << ms;
    }
}

TEST(JsonCodecTest, RejectsExternalOutputConfigOutOfRange) {
    const auto message = [](std::uint64_t port, std::uint64_t payload_type) {
        return nlohmann::json{{"type", "set_external_output_config"},
                              {"request_id", "r1"},
                              {"entity_id", "external_output"},
                              {"expected_revision", 0},
                              {"config",
                               {{"host", "192.0.2.1"},
                                {"port", port},
                                {"source_id", "master"},
                                {"profile", "OPUS_STEREO"},
                                {"payload_type", payload_type},
                                {"crypto_suite", "AES_CM_128_HMAC_SHA1_80"}}}};
    };
    EXPECT_EQ(ui_error(message(0, 111)),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.port"}));
    EXPECT_EQ(ui_error(message(65536, 111)),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.port"}));
    EXPECT_EQ(ui_error(message(5004, 95)),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.payload_type"}));
    EXPECT_EQ(ui_error(message(5004, 128)),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.payload_type"}));
}

/// 正しい set_video_layer_geometry。geometry の 1 つの値だけを差し替えて使う。
nlohmann::json layer_geometry_message(const std::string& key, const nlohmann::json& value) {
    nlohmann::json geometry{{"x", 0.0},          {"y", 0.0},           {"width", 1.0},
                            {"height", 1.0},     {"crop_left", 0.0},   {"crop_top", 0.0},
                            {"crop_right", 0.0}, {"crop_bottom", 0.0}, {"opacity", 1.0}};
    geometry[key] = value;
    return {{"type", "set_video_layer_geometry"},
            {"entity_id", "layer-1"},
            {"seq", 1},
            {"geometry", geometry},
            {"origin", "pv-1"}};
}

TEST(JsonCodecTest, DecodesVideoLayerGeometryAsContinuousCommand) {
    const auto decoded = decode_ui_to_engine(layer_geometry_message("opacity", 0.5).dump());
    ASSERT_TRUE(decoded);
    const auto* command = std::get_if<SetVideoLayerGeometry>(&decoded.value());
    ASSERT_NE(command, nullptr);
    EXPECT_EQ(command->entity_id, "layer-1");
    EXPECT_EQ(command->seq, 1U);
    EXPECT_DOUBLE_EQ(command->geometry.opacity, 0.5);
    EXPECT_EQ(command->origin, "pv-1");
}

TEST(JsonCodecTest, RejectsVideoLayerGeometryOutOfRange) {
    EXPECT_EQ(ui_error(layer_geometry_message("x", kMaxVideoLayerCoordinate + 1.0)),
              (DecodeError{DecodeErrorCode::kOutOfRange, "geometry.x"}));
    EXPECT_EQ(ui_error(layer_geometry_message("crop_left", -0.1)),
              (DecodeError{DecodeErrorCode::kOutOfRange, "geometry.crop_left"}));
    EXPECT_EQ(ui_error(layer_geometry_message("opacity", 1.5)),
              (DecodeError{DecodeErrorCode::kOutOfRange, "geometry.opacity"}));
    EXPECT_EQ(ui_error(layer_geometry_message("width", "wide")),
              (DecodeError{DecodeErrorCode::kWrongType, "geometry.width"}));
}

TEST(JsonCodecTest, RejectsInvalidVideoSourceConfig) {
    const auto message = [](const std::string& key, const nlohmann::json& value) {
        nlohmann::json config{
            {"name", "画面"},          {"kind", "DISPLAY"},  {"path", ""},
            {"window_executable", ""}, {"window_title", ""}, {"display_device", "DISPLAY1"},
            {"capture_cursor", false}};
        config[key] = value;
        return nlohmann::json{{"type", "add_video_source"}, {"request_id", "r1"},
                              {"entity_id", "video"},       {"expected_revision", 1},
                              {"source_id", "src-1"},       {"config", config}};
    };
    ASSERT_TRUE(decode_ui_to_engine(message("name", "画面").dump()));
    EXPECT_EQ(ui_error(message("kind", "CAMERA")),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.kind"}));
    EXPECT_EQ(ui_error(message("window_title", std::string(kMaxTextBytes + 1, 'a'))),
              (DecodeError{DecodeErrorCode::kOutOfRange, "config.window_title"}));
    EXPECT_EQ(ui_error(message("capture_cursor", 1)),
              (DecodeError{DecodeErrorCode::kWrongType, "config.capture_cursor"}));
}

TEST(JsonCodecTest, RejectsVideoCanvasLargerThan32Bits) {
    const nlohmann::json message{
        {"type", "set_video_canvas"},
        {"request_id", "r1"},
        {"entity_id", "video"},
        {"expected_revision", 1},
        {"canvas", {{"width", std::uint64_t{1} << 32}, {"height", 1080}, {"fps", 30}}}};
    EXPECT_EQ(ui_error(message), (DecodeError{DecodeErrorCode::kOutOfRange, "canvas.width"}));
}

TEST(JsonCodecTest, RejectsUnknownSrtpSuite) {
    const nlohmann::json message = {{"type", "set_external_output_config"},
                                    {"request_id", "r1"},
                                    {"entity_id", "external_output"},
                                    {"expected_revision", 0},
                                    {"config",
                                     {{"host", "192.0.2.1"},
                                      {"port", 5004},
                                      {"source_id", "master"},
                                      {"profile", "OPUS_STEREO"},
                                      {"payload_type", 111},
                                      {"crypto_suite", "NULL_HMAC_SHA1_80"}}}};
    EXPECT_EQ(ui_error(message).field, "config.crypto_suite");
}

TEST(JsonCodecTest, RejectsPluginCatalogPageOverTheEntryLimit) {
    const nlohmann::json entry = {{"plugin_id", "VST3-EQ"},
                                  {"name", "EQ"},
                                  {"vendor", ""},
                                  {"version", ""},
                                  {"is_instrument", false}};
    const auto page = [&](std::size_t count) {
        return nlohmann::json{
            {"type", "plugin_catalog_page"},
            {"generation", 1},
            {"offset", 0},
            {"plugins", nlohmann::json(std::vector<nlohmann::json>(count, entry))}};
    };
    EXPECT_TRUE(decode_engine_to_ui(page(kMaxPluginCatalogPageEntries).dump()).has_value());
    EXPECT_EQ(engine_error(page(kMaxPluginCatalogPageEntries + 1)),
              (DecodeError{DecodeErrorCode::kOutOfRange, "plugins"}));
}

TEST(JsonCodecTest, RejectsPluginIdOverTheLimit) {
    const nlohmann::json message = {{"type", "plugin_catalog_page"},
                                    {"generation", 1},
                                    {"offset", 0},
                                    {"plugins",
                                     {{{"plugin_id", std::string(kMaxPluginIdBytes + 1, 'a')},
                                       {"name", "EQ"},
                                       {"vendor", ""},
                                       {"version", ""},
                                       {"is_instrument", false}}}}};
    EXPECT_EQ(engine_error(message).code, DecodeErrorCode::kOutOfRange);
}

TEST(JsonCodecTest, RejectsMalformedLinkStats) {
    EXPECT_EQ(engine_error({{"type", "link_stats"}, {"stats", {{"ch1", 2.5}}}}).code,
              DecodeErrorCode::kWrongType);
    EXPECT_EQ(
        engine_error({{"type", "link_stats"}, {"stats", {{"ch1", {{"jitter_ms", "high"}}}}}}).code,
        DecodeErrorCode::kWrongType);
    EXPECT_EQ(
        engine_error(
            {{"type", "link_stats"},
             {"stats",
              {{"bad id",
                {{"jitter_ms", 1}, {"buffer_ms", 1}, {"late_ratio", 0}, {"loss_ratio", 0}}}}}})
            .code,
        DecodeErrorCode::kOutOfRange);
    // 遅着と欠損の割合がない、または 0〜1 の外。
    EXPECT_EQ(engine_error({{"type", "link_stats"},
                            {"stats", {{"ch1", {{"jitter_ms", 1}, {"buffer_ms", 1}}}}}})
                  .code,
              DecodeErrorCode::kWrongType);
    EXPECT_EQ(
        engine_error(
            {{"type", "link_stats"},
             {"stats",
              {{"ch1",
                {{"jitter_ms", 1}, {"buffer_ms", 1}, {"late_ratio", 1.5}, {"loss_ratio", 0}}}}}})
            .code,
        DecodeErrorCode::kOutOfRange);
    EXPECT_EQ(
        engine_error(
            {{"type", "link_stats"},
             {"stats",
              {{"ch1",
                {{"jitter_ms", 1}, {"buffer_ms", 1}, {"late_ratio", 0}, {"loss_ratio", -0.1}}}}}})
            .code,
        DecodeErrorCode::kOutOfRange);
}

TEST(JsonCodecTest, EncodesDiscreteCommandWithBodyType) {
    const auto encoded = nlohmann::json::parse(
        encode_ui_to_engine(DiscreteCommand{"r9", "client", 4, SelectInput{std::nullopt}}));
    EXPECT_EQ(encoded, (nlohmann::json{{"type", "select_input"},
                                       {"request_id", "r9"},
                                       {"entity_id", "client"},
                                       {"expected_revision", 4},
                                       {"device_id", nullptr}}));
}

// engine_lost は UI ホストが送る種別だけのメッセージで、フィールドを持たない。
TEST(JsonCodecTest, EncodesEngineLostAsTypeOnlyAndRejectsExtraFields) {
    EXPECT_EQ(nlohmann::json::parse(encode_engine_to_ui(EngineLost{})),
              (nlohmann::json{{"type", "engine_lost"}}));
    const auto decoded = decode_engine_to_ui(R"({"type":"engine_lost"})");
    ASSERT_TRUE(decoded);
    EXPECT_TRUE(std::holds_alternative<EngineLost>(decoded.value()));
    EXPECT_EQ(engine_error({{"type", "engine_lost"}, {"reason", "crash"}}),
              (DecodeError{DecodeErrorCode::kUnknownField, "reason"}));
}

}  // namespace
}  // namespace vocroz::control_protocol
