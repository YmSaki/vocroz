// SPDX-License-Identifier: AGPL-3.0-only
//
// 設定ファイルの JSON の変換のテスト。往復で値が変わらないことと、
// 形の合わない入力（壊れたファイル、別の形式のバージョン、型の違い）を拒否することを確かめる。

#include "settings_codec.h"

#include <cstddef>
#include <string>

#include <gtest/gtest.h>

#include "vocroz/control_protocol/constants.h"

namespace vocroz::persistence {
namespace {

session::HostSettings sample_host() {
    session::HostSettings s;
    s.session_name = "日曜の合奏";
    s.output_device_id = "{0.0.0.00000000}.{abc}";
    s.master_gain_db = -6.5;
    namespace cp = control_protocol;
    s.routing.buses.push_back(cp::RoutingBus{"bus-1", "返し", cp::BusKind::kCue});
    s.routing.buses.push_back(cp::RoutingBus{"bus-2", "FX", cp::BusKind::kUser});
    s.routing.outputs.push_back(cp::RoutingOutput{"out-1", "IEM", 4});
    s.routing.sends.push_back(cp::RoutingSend{"send-1", "bus-1", "out-1", cp::SendTap::kPostFader});
    s.routing.sends.push_back(cp::RoutingSend{"send-2", "bus-2", "bus-1", cp::SendTap::kPreFader});
    s.routing.delays.push_back(cp::RoutingDelay{"delay-1", 12.5});
    s.routing.input_delays.push_back(cp::InputDelay{"ch1", 3.0});
    s.routing.inserts.push_back(cp::RoutingInsert{"fx-1", "bus-2", "VST3-Room-1a2b"});
    s.routing.instruments.push_back(
        cp::RoutingInstrument{"inst-1", "ピアノ", "VST3-Piano-9f8e", "bus-2"});
    s.routing.midi_routes.push_back(cp::RoutingMidiRoute{"midi-1", cp::MidiSourceKind::kDevice,
                                                         "\\\\?\\usb#midi-kb", "inst-1"});
    s.route_gains = {{"bus-1", -3.0}, {"send-1", std::nullopt}};
    s.latency_target_ms = 40.0;
    s.external_output.host = "encoder.example";
    s.external_output.port = 6000;
    s.external_output.source_id = "bus-2";
    s.external_output.profile = cp::ExternalOutputProfile::kOpusMono;
    s.external_output.payload_type = 96;
    s.external_output.crypto_suite = cp::SrtpSuite::kAesCm128HmacSha1_32;
    s.recorder.format = cp::RecordingFormat::kFlac;
    s.recorder.folder = "D:/録音";
    s.recorder.sources = {"master", "bus-2"};
    s.video.canvas = cp::VideoCanvas{1280, 720, 60};
    cp::VideoSourceConfig window;
    window.name = "スライド";
    window.kind = cp::VideoSourceKind::kWindow;
    window.window_executable = "POWERPNT.EXE";
    window.window_title = "スライド ショー";
    window.capture_cursor = true;
    cp::VideoSourceConfig logo;
    logo.name = "ロゴ";
    logo.kind = cp::VideoSourceKind::kStillImage;
    logo.path = "images/logo.png";
    s.video.sources = {{"src-slide", window}, {"src-logo", logo}};
    cp::VideoSceneConfig scene;
    scene.name = "スライド";
    scene.layers.push_back(cp::VideoLayer{"layer-1", "src-slide", {}});
    scene.layers.push_back(
        cp::VideoLayer{"layer-2", "src-logo",
                       cp::VideoLayerGeometry{0.8, 0.05, 0.15, 0.1, 0.0, 0.0, 0.1, 0.2, 0.75}});
    s.video.scenes = {{"scene-1", scene}};
    s.video.program_scene_id = "scene-1";
    s.video_output.host = "obs.example";
    s.video_output.port = 10080;
    s.video_output.latency_ms = 2000;
    s.video_output.key_length = cp::VideoOutputKeyLength::kAes256;
    s.video_output.stream_id = "#!::r=live/stage,m=publish";
    s.trusted_plugins = {"VST3-EQ-1a2b", "VST3-Comp-3c4d"};
    return s;
}

session::ClientSettings sample_client() {
    session::ClientSettings s;
    s.display_name = "Vo. さとう";
    s.selected_input_id = "{0.0.1.00000000}.{def}";
    s.send_level_db = 3.0;
    s.input_channels = 2;
    s.output_device_id = "{0.0.0.00000000}.{spk}";
    s.midi_input_id = R"(\\?\usb#vid_0499&pid_1234#midi-keyboard)";
    return s;
}

TEST(SettingsCodecTest, HostSettingsRoundTrip) {
    const auto decoded = decode_host_settings(encode_host_settings(sample_host()));
    ASSERT_TRUE(decoded);
    EXPECT_EQ(*decoded, sample_host());
}

TEST(SettingsCodecTest, HostSettingsRoundTripWithNullFields) {
    session::HostSettings s;
    s.output_device_id = std::nullopt;
    s.master_gain_db = std::nullopt;  // -∞ dB
    const auto decoded = decode_host_settings(encode_host_settings(s));
    ASSERT_TRUE(decoded);
    EXPECT_EQ(*decoded, s);
}

TEST(SettingsCodecTest, ClientSettingsRoundTrip) {
    const auto decoded = decode_client_settings(encode_client_settings(sample_client()));
    ASSERT_TRUE(decoded);
    EXPECT_EQ(*decoded, sample_client());
}

TEST(SettingsCodecTest, ClientSettingsRoundTripWithNoInput) {
    auto s = sample_client();
    s.selected_input_id = std::nullopt;
    const auto decoded = decode_client_settings(encode_client_settings(s));
    ASSERT_TRUE(decoded);
    EXPECT_EQ(*decoded, s);
}

TEST(SettingsCodecTest, ReadsClientSettingsWithoutOrWithInvalidInputChannelsAsMono) {
    // 子機の入力拡張の前のファイルと、範囲外の値は、モノラルとして読み、ほかの設定は引き継ぐ。
    for (const char* channels : {"", R"(,"input_channels":3)", R"(,"input_channels":"2")"}) {
        const auto decoded = decode_client_settings(
            std::string(R"({"schema_version":1,"display_name":"Vo","selected_input_id":null,)") +
            R"("send_level_db":-3.0)" + channels + "}");
        ASSERT_TRUE(decoded) << channels;
        EXPECT_EQ(decoded->input_channels, 1);
        EXPECT_EQ(decoded->send_level_db, -3.0);
    }
}

TEST(SettingsCodecTest, ReadsClientSettingsWithoutReturnOutputAsNone) {
    // 返送モニターの前のファイルには output_device_id がない。「出力なし」として読む。
    const auto decoded = decode_client_settings(
        R"({"schema_version":1,"display_name":"Vo","selected_input_id":null,"send_level_db":0})");
    ASSERT_TRUE(decoded);
    EXPECT_FALSE(decoded->output_device_id);
}

TEST(SettingsCodecTest, ReadsClientSettingsWithoutMidiInputAsNone) {
    // 子機の MIDI の前のファイルには midi_input_id がない。「MIDI
    // なし」として読み、ほかは引き継ぐ。
    const auto decoded = decode_client_settings(
        R"({"schema_version":1,"display_name":"Vo","selected_input_id":null,"send_level_db":-3})");
    ASSERT_TRUE(decoded);
    EXPECT_FALSE(decoded->midi_input_id);
    EXPECT_EQ(decoded->send_level_db, -3.0);
}

TEST(SettingsCodecTest, ClientSettingsRoundTripWithNoMidiInput) {
    auto s = sample_client();
    s.midi_input_id = std::nullopt;
    const auto decoded = decode_client_settings(encode_client_settings(s));
    ASSERT_TRUE(decoded);
    EXPECT_EQ(*decoded, s);
}

TEST(SettingsCodecTest, RejectsClientSettingsWithMidiInputOfAnotherType) {
    EXPECT_FALSE(decode_client_settings(
        R"({"schema_version":1,"display_name":"Vo","selected_input_id":null,"send_level_db":0,)"
        R"("midi_input_id":3})"));
}

TEST(SettingsCodecTest, RejectsClientSettingsWithReturnOutputOfAnotherType) {
    EXPECT_FALSE(decode_client_settings(
        R"({"schema_version":1,"display_name":"Vo","selected_input_id":null,"send_level_db":0,)"
        R"("output_device_id":3})"));
}

TEST(SettingsCodecTest, RejectsTruncatedJson) {
    const auto text = encode_host_settings(sample_host());
    EXPECT_FALSE(decode_host_settings(text.substr(0, text.size() / 2)));
}

TEST(SettingsCodecTest, RejectsGarbageAndEmptyText) {
    EXPECT_FALSE(decode_host_settings(""));
    EXPECT_FALSE(decode_host_settings(std::string(16, '\0')));
    EXPECT_FALSE(decode_client_settings("[1, 2, 3]"));
}

TEST(SettingsCodecTest, RejectsUnknownSchemaVersion) {
    EXPECT_FALSE(decode_host_settings(
        R"({"schema_version":2,"session_name":"","output_device_id":null,"master_gain_db":0})"));
    EXPECT_FALSE(
        decode_host_settings(R"({"session_name":"","output_device_id":null,"master_gain_db":0})"));
}

TEST(SettingsCodecTest, RejectsWrongTypes) {
    EXPECT_FALSE(decode_host_settings(
        R"({"schema_version":1,"session_name":1,"output_device_id":null,"master_gain_db":0})"));
    EXPECT_FALSE(decode_host_settings(
        R"({"schema_version":1,"session_name":"","output_device_id":3,"master_gain_db":0})"));
    EXPECT_FALSE(decode_host_settings(
        R"({"schema_version":1,"session_name":"","output_device_id":null,"master_gain_db":"0"})"));
    EXPECT_FALSE(decode_client_settings(
        R"({"schema_version":1,"display_name":"a","selected_input_id":null,"send_level_db":null})"));
}

TEST(SettingsCodecTest, RejectsMissingFields) {
    EXPECT_FALSE(decode_host_settings(R"({"schema_version":1,"session_name":""})"));
    EXPECT_FALSE(decode_client_settings(R"({"schema_version":1,"display_name":"a"})"));
}

TEST(SettingsCodecTest, IgnoresUnknownFields) {
    // 知らないフィールドは無視する（形式のバージョンを上げずに足せるようにするため）。
    const auto decoded = decode_client_settings(
        R"({"schema_version":1,"display_name":"a","selected_input_id":null,"send_level_db":-3,"extra":true})");
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->send_level_db, -3.0);
}

TEST(SettingsCodecTest, ReadsHostSettingsSavedBeforeRoutingWasPersisted) {
    const auto decoded = decode_host_settings(
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3})");
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->session_name, "a");
    EXPECT_EQ(decoded->routing, control_protocol::RoutingConfig{});
    EXPECT_TRUE(decoded->route_gains.empty());
    EXPECT_EQ(decoded->latency_target_ms, session::kDefaultLatencyTargetMs);
}

TEST(SettingsCodecTest, ReadsHostSettingsSavedBeforeExternalOutputAsUnset) {
    const auto decoded = decode_host_settings(
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3})");
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->external_output, control_protocol::ExternalOutputConfig{});
}

TEST(SettingsCodecTest, RejectsMalformedExternalOutput) {
    const std::string head =
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3,"external_output":)";
    const std::string valid =
        R"({"host":"192.0.2.1","port":5004,"source_id":"master","profile":"opus_stereo","payload_type":111,"crypto_suite":"aes_cm_128_hmac_sha1_80"})";
    EXPECT_TRUE(decode_host_settings(head + valid + "}"));
    EXPECT_FALSE(decode_host_settings(head + R"("x"})"));
    // ペイロードタイプが動的な範囲の外、ポートが 0、知らない暗号スイート。
    for (const auto& [from, to] : {std::pair{"111", "95"}, std::pair{"5004", "0"},
                                   std::pair{"aes_cm_128_hmac_sha1_80", "null_cipher"}}) {
        std::string broken = valid;
        broken.replace(broken.find(from), std::string(from).size(), to);
        EXPECT_FALSE(decode_host_settings(head + broken + "}")) << broken;
    }
}

TEST(SettingsCodecTest, ReadsHostSettingsSavedBeforeRecorderAsDefault) {
    const auto decoded = decode_host_settings(
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3})");
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->recorder, control_protocol::RecorderConfig{});
}

TEST(SettingsCodecTest, RejectsMalformedRecorder) {
    const std::string head =
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3,"recorder":)";
    EXPECT_TRUE(decode_host_settings(head + R"({"format":"wav","folder":"","sources":[]}})"));
    EXPECT_FALSE(decode_host_settings(head + R"("x"})"));
    EXPECT_FALSE(decode_host_settings(head + R"({"format":"mp3","folder":"","sources":[]}})"));
    EXPECT_FALSE(decode_host_settings(head + R"({"format":"wav","folder":"","sources":[1]}})"));
    EXPECT_FALSE(decode_host_settings(head + R"({"format":"wav","sources":[]}})"));
}

TEST(SettingsCodecTest, ReadsHostSettingsSavedBeforeVideoAsEmptyProduction) {
    const auto decoded = decode_host_settings(
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3})");
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->video, session::SavedVideo{});
}

TEST(SettingsCodecTest, RejectsMalformedVideo) {
    const std::string head =
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3,"video":)";
    const std::string canvas = R"("canvas":{"width":1920,"height":1080,"fps":30})";
    EXPECT_TRUE(decode_host_settings(head + "{" + canvas +
                                     R"(,"sources":[],"scenes":[],"program_scene_id":null}})"));
    EXPECT_FALSE(decode_host_settings(head + R"("x"})"));
    // キャンバスがない
    EXPECT_FALSE(
        decode_host_settings(head + R"({"sources":[],"scenes":[],"program_scene_id":null}})"));
    // 知らないソースの種類
    EXPECT_FALSE(decode_host_settings(
        head + "{" + canvas +
        R"(,"sources":[{"id":"src-1","name":"","kind":"camera","path":"","window_executable":"","window_title":"","display_device":"","capture_cursor":false}],"scenes":[],"program_scene_id":null}})"));
    // レイヤーの値が数でない
    EXPECT_FALSE(decode_host_settings(
        head + "{" + canvas +
        R"(,"sources":[],"scenes":[{"id":"scene-1","name":"","layers":[{"layer_id":"layer-1","source_id":"src-1","x":"0","y":0,"width":1,"height":1,"crop_left":0,"crop_top":0,"crop_right":0,"crop_bottom":0,"opacity":1}]}],"program_scene_id":null}})"));
}

TEST(SettingsCodecTest, ReadsHostSettingsSavedBeforeVideoOutputAsUnset) {
    const auto decoded = decode_host_settings(
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3})");
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->video_output, control_protocol::VideoOutputConfig{});
}

TEST(SettingsCodecTest, ReadsHostSettingsSavedBeforeTrustedPluginsAsAllOutOfProcess) {
    const auto decoded = decode_host_settings(
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3})");
    ASSERT_TRUE(decoded);
    EXPECT_TRUE(decoded->trusted_plugins.empty());
}

TEST(SettingsCodecTest, RejectsMalformedTrustedPlugins) {
    const std::string head =
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3,"trusted_plugins":)";
    EXPECT_TRUE(decode_host_settings(head + R"(["VST3-EQ-1"]})"));
    EXPECT_FALSE(decode_host_settings(head + R"("VST3-EQ-1"})"));
    EXPECT_FALSE(decode_host_settings(head + R"([1]})"));
    EXPECT_FALSE(decode_host_settings(head + R"([""]})"));
    EXPECT_FALSE(decode_host_settings(head + R"(["VST3-EQ-1","VST3-EQ-1"]})"));
    const std::string too_long(control_protocol::kMaxPluginIdBytes + 1, 'x');
    EXPECT_FALSE(decode_host_settings(head + "[\"" + too_long + "\"]}"));
    std::string many = "[";
    for (std::size_t i = 0; i <= session::kMaxTrustedPlugins; ++i) {
        many += (i == 0 ? "\"p" : ",\"p") + std::to_string(i) + "\"";
    }
    EXPECT_FALSE(decode_host_settings(head + many + "]}"));
}

TEST(SettingsCodecTest, RejectsMalformedVideoOutput) {
    const std::string head =
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3,"video_output":)";
    const std::string valid =
        R"({"host":"192.0.2.1","port":9000,"latency_ms":120,"key_length":"aes128","stream_id":""})";
    EXPECT_TRUE(decode_host_settings(head + valid + "}"));
    EXPECT_FALSE(decode_host_settings(head + R"("x"})"));
    // ポートが 0、latency が範囲の外、知らない鍵長。
    for (const auto& [from, to] :
         {std::pair{"9000", "0"}, std::pair{"120", "10"}, std::pair{"aes128", "aes192"}}) {
        std::string broken = valid;
        broken.replace(broken.find(from), std::string(from).size(), to);
        EXPECT_FALSE(decode_host_settings(head + broken + "}")) << broken;
    }
}

TEST(SettingsCodecTest, RejectsLatencyTargetOfWrongType) {
    EXPECT_FALSE(decode_host_settings(
        R"({"schema_version":1,"session_name":"a","output_device_id":null,"master_gain_db":-3,"latency_target_ms":"20"})"));
}

TEST(SettingsCodecTest, RejectsMalformedRouting) {
    const std::string head =
        R"({"schema_version":1,"session_name":"","output_device_id":null,"master_gain_db":0,)";
    const std::string empty_lists = R"("outputs":[],"sends":[],"delays":[],"input_delays":[])";
    EXPECT_TRUE(decode_host_settings(head + R"("routing":{"buses":[],)" + empty_lists +
                                     R"(},"route_gains":[]})"));
    // 知らないバスの種類
    EXPECT_FALSE(decode_host_settings(
        head + R"("routing":{"buses":[{"entity_id":"bus-1","name":"","kind":"aux"}],)" +
        empty_lists + R"(},"route_gains":[]})"));
    // 一覧が欠けている
    EXPECT_FALSE(decode_host_settings(head + R"("routing":{"buses":[]},"route_gains":[]})"));
    // フェーダーの値だけがある
    EXPECT_FALSE(decode_host_settings(head + R"("route_gains":[]})"));
    // 負の出力チャンネル
    EXPECT_FALSE(decode_host_settings(
        head +
        R"("routing":{"buses":[],"outputs":[{"entity_id":"out-1","name":"","device_channel":-2}],"sends":[],"delays":[],"input_delays":[]},"route_gains":[]})"));
    // プラグインの識別子のない挿入
    EXPECT_FALSE(decode_host_settings(
        head + R"("routing":{"buses":[],)" + empty_lists +
        R"(,"inserts":[{"entity_id":"fx-1","target":"master"}]},"route_gains":[]})"));
}

TEST(SettingsCodecTest, ReadsRoutingSavedBeforeInsertsWithoutInserts) {
    const auto decoded = decode_host_settings(
        R"({"schema_version":1,"session_name":"","output_device_id":null,"master_gain_db":0,)"
        R"("routing":{"buses":[],"outputs":[],"sends":[],"delays":[],"input_delays":[]},)"
        R"("route_gains":[]})");
    ASSERT_TRUE(decoded);
    EXPECT_TRUE(decoded->routing.inserts.empty());
    EXPECT_TRUE(decoded->routing.instruments.empty());
    EXPECT_TRUE(decoded->routing.midi_routes.empty());
}

TEST(SettingsCodecTest, RejectsMidiRouteWithUnknownSourceKind) {
    EXPECT_FALSE(decode_host_settings(
        R"({"schema_version":1,"session_name":"","output_device_id":null,"master_gain_db":0,)"
        R"("routing":{"buses":[],"outputs":[],"sends":[],"delays":[],"input_delays":[],)"
        R"("inserts":[],"instruments":[],"midi_routes":[{"entity_id":"midi-1",)"
        R"("source_kind":"network","source_id":"x","instrument":"inst-1"}]},)"
        R"("route_gains":[]})"));
}

}  // namespace
}  // namespace vocroz::persistence
