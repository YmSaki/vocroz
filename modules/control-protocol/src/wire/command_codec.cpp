// SPDX-License-Identifier: AGPL-3.0-only
//
// UI からエンジンへのメッセージと JSON の変換の実装。
// 種別ごとのフィールドは write_fields() と read_fields()
// の組で書き、フィールドのないコマンドは何もしない。

#include "wire/command_codec.h"

#include <cstdint>
#include <type_traits>

#include "vocroz/control_protocol/constants.h"

#include "wire/entity_codec.h"
#include "wire/field_rules.h"
#include "wire/json_values.h"
#include "wire/message_types.h"
#include "wire/object_reader.h"
#include "wire/video_entity_codec.h"

namespace vocroz::control_protocol::wire {
namespace {

void write_fields(nlohmann::json& out, const SetChannelMute& command) {
    out["muted"] = command.muted;
}
void read_fields(ObjectReader& r, SetChannelMute& command) {
    command.muted = r.boolean("muted");
}

void write_fields(nlohmann::json& out, const SetMasterMute& command) {
    out["muted"] = command.muted;
}
void read_fields(ObjectReader& r, SetMasterMute& command) {
    command.muted = r.boolean("muted");
}

void write_fields(nlohmann::json& out, const Join& command) {
    out["invite"] = command.invite;
}
void read_fields(ObjectReader& r, Join& command) {
    command.invite = r.text("invite", kInviteRule);
}

void write_fields(nlohmann::json& out, const SelectInput& command) {
    out["device_id"] = nullable(command.device_id);
}
void read_fields(ObjectReader& r, SelectInput& command) {
    command.device_id = r.nullable_text("device_id", kDeviceIdRule);
}

void write_fields(nlohmann::json& out, const SelectMidiInput& command) {
    out["device_id"] = nullable(command.device_id);
}
void read_fields(ObjectReader& r, SelectMidiInput& command) {
    command.device_id = r.nullable_text("device_id", kMidiDeviceIdRule);
}

void write_fields(nlohmann::json& out, const SelectOutput& command) {
    out["device_id"] = nullable(command.device_id);
}
void read_fields(ObjectReader& r, SelectOutput& command) {
    command.device_id = r.nullable_text("device_id", kDeviceIdRule);
}

void write_fields(nlohmann::json& out, const SetInputChannels& command) {
    out["channels"] = command.channels;
}
void read_fields(ObjectReader& r, SetInputChannels& command) {
    const std::uint64_t channels = r.counter("channels");
    if (channels < 1 || channels > kMaxInputChannels) {
        r.fail(DecodeErrorCode::kOutOfRange, "channels");
        return;
    }
    command.channels = static_cast<std::uint8_t>(channels);
}

void write_fields(nlohmann::json& out, const SetAppAudio& command) {
    out["enabled"] = command.enabled;
}
void read_fields(ObjectReader& r, SetAppAudio& command) {
    command.enabled = r.boolean("enabled");
}

void write_fields(nlohmann::json& out, const SetSendMute& command) {
    out["muted"] = command.muted;
}
void read_fields(ObjectReader& r, SetSendMute& command) {
    command.muted = r.boolean("muted");
}

void write_fields(nlohmann::json& out, const StageRouting& command) {
    out["config"] = write_json(command.config);
}
void read_fields(ObjectReader& r, StageRouting& command) {
    command.config = r.nested<RoutingConfig>("config", read_routing_config);
}

void write_fields(nlohmann::json& out, const CommitRouting& command) {
    out["approve_feedback"] = command.approve_feedback;
}
void read_fields(ObjectReader& r, CommitRouting& command) {
    command.approve_feedback = r.boolean("approve_feedback");
}

void write_fields(nlohmann::json& out, const SetRouteMute& command) {
    out["muted"] = command.muted;
}
void read_fields(ObjectReader& r, SetRouteMute& command) {
    command.muted = r.boolean("muted");
}

void write_fields(nlohmann::json& out, const SetReturnMute& command) {
    out["muted"] = command.muted;
}
void read_fields(ObjectReader& r, SetReturnMute& command) {
    command.muted = r.boolean("muted");
}

void write_fields(nlohmann::json& out, const SetLatencyTarget& command) {
    out["target_ms"] = command.target_ms;
}
void read_fields(ObjectReader& r, SetLatencyTarget& command) {
    command.target_ms = r.number("target_ms", kMinLatencyTargetMs, kMaxLatencyTargetMs);
}

void write_fields(nlohmann::json& out, const SetExternalOutputConfig& command) {
    out["config"] = write_json(command.config);
}
void read_fields(ObjectReader& r, SetExternalOutputConfig& command) {
    command.config = r.nested<ExternalOutputConfig>("config", read_external_output_config);
}

void write_fields(nlohmann::json& out, const SetExternalOutputKey& command) {
    out["key"] = command.key;
}
void read_fields(ObjectReader& r, SetExternalOutputKey& command) {
    command.key = r.text("key", kSrtpKeyRule);
}

void write_fields(nlohmann::json& out, const SetExternalOutputRunning& command) {
    out["running"] = command.running;
}
void read_fields(ObjectReader& r, SetExternalOutputRunning& command) {
    command.running = r.boolean("running");
}

void write_fields(nlohmann::json& out, const OpenPluginEditor& command) {
    out["insert_id"] = command.insert_id;
}
void read_fields(ObjectReader& r, OpenPluginEditor& command) {
    command.insert_id = r.text("insert_id", kIdentifierRule);
}

void write_fields(nlohmann::json& out, const ReloadPlugin& command) {
    out["insert_id"] = command.insert_id;
}
void read_fields(ObjectReader& r, ReloadPlugin& command) {
    command.insert_id = r.text("insert_id", kIdentifierRule);
}

void write_fields(nlohmann::json& out, const SetPluginTrusted& command) {
    out["plugin_id"] = command.plugin_id;
    out["trusted"] = command.trusted;
}
void read_fields(ObjectReader& r, SetPluginTrusted& command) {
    command.plugin_id = r.text("plugin_id", kPluginIdRule);
    command.trusted = r.boolean("trusted");
}

void write_fields(nlohmann::json& out, const SetRecorderConfig& command) {
    out["config"] = write_json(command.config);
}
void read_fields(ObjectReader& r, SetRecorderConfig& command) {
    command.config = r.nested<RecorderConfig>("config", read_recorder_config);
}

void write_fields(nlohmann::json& out, const SetRecording& command) {
    out["recording"] = command.recording;
}
void read_fields(ObjectReader& r, SetRecording& command) {
    command.recording = r.boolean("recording");
}

void write_fields(nlohmann::json& out, const LoadMedia& command) {
    out["path"] = command.path;
}
void read_fields(ObjectReader& r, LoadMedia& command) {
    command.path = r.text("path", kMediaPathRule);
}

void write_fields(nlohmann::json& out, const SetMediaTransport& command) {
    out["transport"] = enum_json(command.transport);
}
void read_fields(ObjectReader& r, SetMediaTransport& command) {
    command.transport = r.enumeration<MediaTransport>("transport");
}

void write_fields(nlohmann::json& out, const SeekMedia& command) {
    out["position_ms"] = command.position_ms;
}
void read_fields(ObjectReader& r, SeekMedia& command) {
    command.position_ms = r.counter("position_ms");
}

void write_fields(nlohmann::json& out, const SetMediaTarget& command) {
    out["target"] = command.target;
}
void read_fields(ObjectReader& r, SetMediaTarget& command) {
    command.target = r.text("target", kIdentifierRule);
}

void write_fields(nlohmann::json& out, const AddVideoSource& command) {
    out["source_id"] = command.source_id;
    out["config"] = write_json(command.config);
}
void read_fields(ObjectReader& r, AddVideoSource& command) {
    command.source_id = r.text("source_id", kIdentifierRule);
    command.config = r.nested<VideoSourceConfig>("config", read_video_source_config);
}

void write_fields(nlohmann::json& out, const SetVideoSource& command) {
    out["config"] = write_json(command.config);
}
void read_fields(ObjectReader& r, SetVideoSource& command) {
    command.config = r.nested<VideoSourceConfig>("config", read_video_source_config);
}

void write_fields(nlohmann::json& out, const AddVideoScene& command) {
    out["scene_id"] = command.scene_id;
    out["config"] = write_json(command.config);
}
void read_fields(ObjectReader& r, AddVideoScene& command) {
    command.scene_id = r.text("scene_id", kIdentifierRule);
    command.config = r.nested<VideoSceneConfig>("config", read_video_scene_config);
}

void write_fields(nlohmann::json& out, const SetVideoScene& command) {
    out["config"] = write_json(command.config);
}
void read_fields(ObjectReader& r, SetVideoScene& command) {
    command.config = r.nested<VideoSceneConfig>("config", read_video_scene_config);
}

void write_fields(nlohmann::json& out, const SetProgramScene& command) {
    out["scene_id"] = nullable(command.scene_id);
}
void read_fields(ObjectReader& r, SetProgramScene& command) {
    command.scene_id = r.nullable_text("scene_id", kIdentifierRule);
}

void write_fields(nlohmann::json& out, const SetVideoCanvas& command) {
    out["canvas"] = write_json(command.canvas);
}
void read_fields(ObjectReader& r, SetVideoCanvas& command) {
    command.canvas = r.nested<VideoCanvas>("canvas", read_video_canvas);
}

void write_fields(nlohmann::json& out, const SetVideoPreview& command) {
    out["enabled"] = command.enabled;
}
void read_fields(ObjectReader& r, SetVideoPreview& command) {
    command.enabled = r.boolean("enabled");
}

void write_fields(nlohmann::json& out, const SetVideoRecording& command) {
    out["recording"] = command.recording;
}
void read_fields(ObjectReader& r, SetVideoRecording& command) {
    command.recording = r.boolean("recording");
}

void write_fields(nlohmann::json& out, const SetVideoOutputConfig& command) {
    out["config"] = write_json(command.config);
}
void read_fields(ObjectReader& r, SetVideoOutputConfig& command) {
    command.config = r.nested<VideoOutputConfig>("config", read_video_output_config);
}

void write_fields(nlohmann::json& out, const SetVideoOutputPassphrase& command) {
    out["passphrase"] = command.passphrase;
}
void read_fields(ObjectReader& r, SetVideoOutputPassphrase& command) {
    command.passphrase = r.text("passphrase", kPassphraseRule);
}

void write_fields(nlohmann::json& out, const SetVideoOutputRunning& command) {
    out["running"] = command.running;
}
void read_fields(ObjectReader& r, SetVideoOutputRunning& command) {
    command.running = r.boolean("running");
}

void write_fields(nlohmann::json& out, const SetVideoLayerGeometry& command) {
    out["entity_id"] = command.entity_id;
    out["seq"] = command.seq;
    out["geometry"] = write_json(command.geometry);
    out["origin"] = command.origin;
}
void read_fields(ObjectReader& r, SetVideoLayerGeometry& command) {
    command.entity_id = r.text("entity_id", kIdentifierRule);
    command.seq = r.counter("seq");
    command.geometry = r.nested<VideoLayerGeometry>("geometry", read_video_layer_geometry);
    command.origin = r.text("origin", kIdentifierRule);
}

void write_fields(nlohmann::json& out, const SetGain& command) {
    out["entity_id"] = command.entity_id;
    out["seq"] = command.seq;
    out["gain_db"] = nullable(command.gain_db);
    out["origin"] = command.origin;
}
void read_fields(ObjectReader& r, SetGain& command) {
    command.entity_id = r.text("entity_id", kIdentifierRule);
    command.seq = r.counter("seq");
    command.gain_db = r.gain("gain_db");
    command.origin = r.text("origin", kIdentifierRule);
}

void write_fields(nlohmann::json& out, const DiscreteCommand& command) {
    out["request_id"] = command.request_id;
    out["entity_id"] = command.entity_id;
    out["expected_revision"] = command.expected_revision;
    std::visit(
        [&out](const auto& body) {
            out["type"] = type_name_of(body);
            if constexpr (!std::is_empty_v<std::decay_t<decltype(body)>>) {
                write_fields(out, body);
            }
        },
        command.body);
}

/// 離散コマンド以外の、UI からエンジンへのメッセージ。
using OtherMessage = std::variant<Hello, SetGain, SetVideoLayerGeometry>;

/// 種別が T のメッセージのフィールドを読む。
template <typename T>
T read_body(ObjectReader& r) {
    T value{};
    if constexpr (!std::is_empty_v<T>) {
        read_fields(r, value);
    }
    return value;
}

}  // namespace

nlohmann::json write_ui_to_engine(const UiToEngineMessage& message) {
    auto out = nlohmann::json::object();
    std::visit(
        [&out](const auto& alternative) {
            using T = std::decay_t<decltype(alternative)>;
            if constexpr (std::is_same_v<T, DiscreteCommand>) {
                // 離散コマンドの type は本体の種別で決まる。
                write_fields(out, alternative);
            } else {
                out["type"] = type_name_of(alternative);
                if constexpr (!std::is_empty_v<T>) {
                    write_fields(out, alternative);
                }
            }
        },
        message);
    return out;
}

common::Result<UiToEngineMessage, DecodeError> read_ui_to_engine(const nlohmann::json& value) {
    if (!value.is_object()) {
        return common::make_unexpected(DecodeError{DecodeErrorCode::kNotObject, {}});
    }
    ObjectReader r{value};
    const auto type = r.text("type", kTypeRule);
    if (!r.ok()) {
        // type がないか不正なら、ほかのフィールドは読まずに返す。
        return common::make_unexpected(r.finish().error());
    }

    std::optional<UiToEngineMessage> message;
    const auto read_tagged = [&r](auto tag) { return read_body<typename decltype(tag)::type>(r); };
    if (auto body = read_alternative<DiscreteCommandBody>(type, read_tagged)) {
        DiscreteCommand command;
        command.request_id = r.text("request_id", kIdentifierRule);
        command.entity_id = r.text("entity_id", kIdentifierRule);
        command.expected_revision = r.counter("expected_revision");
        command.body = std::move(*body);
        message = std::move(command);
    } else if (auto other = read_alternative<OtherMessage>(type, read_tagged)) {
        message = std::visit([](auto&& alternative) -> UiToEngineMessage { return alternative; },
                             std::move(*other));
    }
    if (!message) {
        return common::make_unexpected(DecodeError{DecodeErrorCode::kUnknownType, "type"});
    }
    if (auto finished = r.finish(); !finished) {
        return common::make_unexpected(finished.error());
    }
    return std::move(*message);
}

}  // namespace vocroz::control_protocol::wire
