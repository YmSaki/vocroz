// SPDX-License-Identifier: AGPL-3.0-only
//
// 状態の DTO と JSON の変換の実装。フィールドの名前と規則は、書き出しと読み込みで同じ順に並べる。

#include "wire/entity_codec.h"

#include <cstdint>
#include <limits>

#include "vocroz/control_protocol/constants.h"

#include "wire/field_rules.h"
#include "wire/json_values.h"
#include "wire/object_reader.h"

namespace vocroz::control_protocol::wire {
namespace {

// 無名名前空間の write_json() が公開の write_json() を隠さないようにする。
using wire::write_json;

// 1 以上 max 以下の小さな整数（チャンネル数、入力の番号）を読む。
std::uint8_t small_count(ObjectReader& r, std::string_view key, std::size_t max) {
    const std::uint64_t value = r.counter(key);
    if (value < 1 || value > max) {
        r.fail(DecodeErrorCode::kOutOfRange, key);
        return 1;
    }
    return static_cast<std::uint8_t>(value);
}

// ルーティングの構成の要素は構成の中でだけ使うので、公開せずにここで変換する。

nlohmann::json write_json(const RoutingInstrument& instrument) {
    return {
        {"entity_id", instrument.entity_id},
        {"name", instrument.name},
        {"plugin_id", instrument.plugin_id},
        {"target", instrument.target},
    };
}

common::Result<RoutingInstrument, DecodeError> read_routing_instrument(
    const nlohmann::json& value) {
    return read_object<RoutingInstrument>(value, [](ObjectReader& r) {
        RoutingInstrument instrument;
        instrument.entity_id = r.text("entity_id", kIdentifierRule);
        instrument.name = r.text("name", kTextRule);
        instrument.plugin_id = r.text("plugin_id", kPluginIdRule);
        instrument.target = r.text("target", kIdentifierRule);
        return instrument;
    });
}

nlohmann::json write_json(const RoutingMidiRoute& route) {
    return {
        {"entity_id", route.entity_id},
        {"source_kind", enum_json(route.source_kind)},
        {"source_id", route.source_id},
        {"instrument", route.instrument},
    };
}

common::Result<RoutingMidiRoute, DecodeError> read_routing_midi_route(const nlohmann::json& value) {
    return read_object<RoutingMidiRoute>(value, [](ObjectReader& r) {
        RoutingMidiRoute route;
        route.entity_id = r.text("entity_id", kIdentifierRule);
        route.source_kind = r.enumeration<MidiSourceKind>("source_kind");
        // ポートの ID は OS が決める文字列なので、ストリップの ID も含められる MIDI デバイスの
        // ID の規則で読む。
        route.source_id = r.text("source_id", kMidiDeviceIdRule);
        route.instrument = r.text("instrument", kIdentifierRule);
        return route;
    });
}

nlohmann::json write_json(const MidiDevice& device) {
    return {
        {"id", device.id},
        {"name", device.name},
    };
}

common::Result<MidiDevice, DecodeError> read_midi_device(const nlohmann::json& value) {
    return read_object<MidiDevice>(value, [](ObjectReader& r) {
        MidiDevice device;
        device.id = r.text("id", kMidiDeviceIdRule);
        device.name = r.text("name", kTextRule);
        return device;
    });
}

nlohmann::json write_json(const RoutingBus& bus) {
    return {
        {"entity_id", bus.entity_id},
        {"name", bus.name},
        {"kind", enum_json(bus.kind)},
    };
}

common::Result<RoutingBus, DecodeError> read_routing_bus(const nlohmann::json& value) {
    return read_object<RoutingBus>(value, [](ObjectReader& r) {
        RoutingBus bus;
        bus.entity_id = r.text("entity_id", kIdentifierRule);
        bus.name = r.text("name", kTextRule);
        bus.kind = r.enumeration<BusKind>("kind");
        return bus;
    });
}

nlohmann::json write_json(const RoutingOutput& output) {
    return {
        {"entity_id", output.entity_id},
        {"name", output.name},
        {"device_channel", output.device_channel},
    };
}

common::Result<RoutingOutput, DecodeError> read_routing_output(const nlohmann::json& value) {
    return read_object<RoutingOutput>(value, [](ObjectReader& r) {
        RoutingOutput output;
        output.entity_id = r.text("entity_id", kIdentifierRule);
        output.name = r.text("name", kTextRule);
        // チャンネル数の上限は出力デバイスとミキサーの知識なので、範囲は session が確かめる。
        output.device_channel = r.counter("device_channel");
        return output;
    });
}

nlohmann::json write_json(const RoutingSend& send) {
    return {
        {"entity_id", send.entity_id},
        {"from", send.from},
        {"to", send.to},
        {"tap", enum_json(send.tap)},
    };
}

common::Result<RoutingSend, DecodeError> read_routing_send(const nlohmann::json& value) {
    return read_object<RoutingSend>(value, [](ObjectReader& r) {
        RoutingSend send;
        send.entity_id = r.text("entity_id", kIdentifierRule);
        send.from = r.text("from", kIdentifierRule);
        send.to = r.text("to", kIdentifierRule);
        send.tap = r.enumeration<SendTap>("tap");
        return send;
    });
}

nlohmann::json write_json(const RoutingDelay& delay) {
    return {
        {"entity_id", delay.entity_id},
        {"delay_ms", delay.delay_ms},
    };
}

common::Result<RoutingDelay, DecodeError> read_routing_delay(const nlohmann::json& value) {
    return read_object<RoutingDelay>(value, [](ObjectReader& r) {
        RoutingDelay delay;
        delay.entity_id = r.text("entity_id", kIdentifierRule);
        delay.delay_ms = r.number("delay_ms", 0.0, kMaxRoutingDelayMs);
        return delay;
    });
}

nlohmann::json write_json(const InputDelay& delay) {
    return {
        {"strip_id", delay.strip_id},
        {"delay_ms", delay.delay_ms},
    };
}

common::Result<InputDelay, DecodeError> read_input_delay(const nlohmann::json& value) {
    return read_object<InputDelay>(value, [](ObjectReader& r) {
        InputDelay delay;
        delay.strip_id = r.text("strip_id", kIdentifierRule);
        delay.delay_ms = r.number("delay_ms", 0.0, kMaxRoutingDelayMs);
        return delay;
    });
}

nlohmann::json write_json(const RoutingInsert& insert) {
    return {
        {"entity_id", insert.entity_id},
        {"target", insert.target},
        {"plugin_id", insert.plugin_id},
    };
}

common::Result<RoutingInsert, DecodeError> read_routing_insert(const nlohmann::json& value) {
    return read_object<RoutingInsert>(value, [](ObjectReader& r) {
        RoutingInsert insert;
        insert.entity_id = r.text("entity_id", kIdentifierRule);
        insert.target = r.text("target", kIdentifierRule);
        insert.plugin_id = r.text("plugin_id", kPluginIdRule);
        return insert;
    });
}

nlohmann::json write_json(const RoutingCheck& check) {
    return {
        {"issue", enum_json(check.issue)},
        {"issue_entity_id", nullable(check.issue_entity_id)},
        {"looped_entity_ids", check.looped_entity_ids},
        {"needs_approval", check.needs_approval},
    };
}

common::Result<RoutingCheck, DecodeError> read_routing_check(const nlohmann::json& value) {
    return read_object<RoutingCheck>(value, [](ObjectReader& r) {
        RoutingCheck check;
        check.issue = r.nullable_enumeration<RoutingIssue>("issue");
        check.issue_entity_id = r.nullable_text("issue_entity_id", kIdentifierRule);
        check.looped_entity_ids = r.list<std::string>("looped_entity_ids", read_identifier);
        check.needs_approval = r.boolean("needs_approval");
        return check;
    });
}

nlohmann::json write_json(const StagedRouting& staged) {
    return {
        {"config", write_json(staged.config)},
        {"check", write_json(staged.check)},
    };
}

common::Result<StagedRouting, DecodeError> read_staged_routing(const nlohmann::json& value) {
    return read_object<StagedRouting>(value, [](ObjectReader& r) {
        StagedRouting staged;
        staged.config = r.nested<RoutingConfig>("config", read_routing_config);
        staged.check = r.nested<RoutingCheck>("check", read_routing_check);
        return staged;
    });
}

// 要素の write_json() より後に置き、配列の要素の型の write_json() を見つけられるようにする。
/// DTO の配列を JSON の配列にする。
template <typename T>
nlohmann::json write_array(const std::vector<T>& items) {
    auto array = nlohmann::json::array();
    for (const auto& item : items) {
        array.push_back(write_json(item));
    }
    return array;
}

}  // namespace

common::Result<std::string, DecodeError> read_identifier(const nlohmann::json& value) {
    if (!value.is_string()) {
        return common::make_unexpected(DecodeError{DecodeErrorCode::kWrongType, {}});
    }
    const auto& text = value.get_ref<const std::string&>();
    if (!satisfies(text, kIdentifierRule)) {
        return common::make_unexpected(DecodeError{DecodeErrorCode::kOutOfRange, {}});
    }
    return text;
}

nlohmann::json write_json(const OutputDevice& device) {
    return {
        {"id", device.id},
        {"name", device.name},
    };
}

common::Result<OutputDevice, DecodeError> read_output_device(const nlohmann::json& value) {
    return read_object<OutputDevice>(value, [](ObjectReader& r) {
        OutputDevice device;
        device.id = r.text("id", kDeviceIdRule);
        device.name = r.text("name", kTextRule);
        return device;
    });
}

nlohmann::json write_json(const SessionInfo& session) {
    return {
        {"entity_id", session.entity_id},
        {"revision", session.revision},
        {"name", session.name},
        {"state", enum_json(session.state)},
        {"error_code", enum_json(session.error_code)},
        {"invite_url", nullable(session.invite_url)},
        {"output_device_state", enum_json(session.output_device_state)},
        {"output_device_name", nullable(session.output_device_name)},
        {"output_device_id", nullable(session.output_device_id)},
        {"output_devices", write_array(session.output_devices)},
        {"latency_target_ms", session.latency_target_ms},
        {"midi_devices", write_array(session.midi_devices)},
    };
}

common::Result<SessionInfo, DecodeError> read_session_info(const nlohmann::json& value) {
    return read_object<SessionInfo>(value, [](ObjectReader& r) {
        SessionInfo session;
        session.entity_id = r.text("entity_id", kIdentifierRule);
        session.revision = r.counter("revision");
        session.name = r.text("name", kTextRule);
        session.state = r.enumeration<SessionState>("state");
        session.error_code = r.nullable_enumeration<ErrorCode>("error_code");
        session.invite_url = r.nullable_text("invite_url", kUrlRule);
        session.output_device_state = r.enumeration<OutputDeviceState>("output_device_state");
        session.output_device_name = r.nullable_text("output_device_name", kTextRule);
        session.output_device_id = r.nullable_text("output_device_id", kDeviceIdRule);
        session.output_devices = r.list<OutputDevice>("output_devices", read_output_device);
        session.latency_target_ms =
            r.number("latency_target_ms", kMinLatencyTargetMs, kMaxLatencyTargetMs);
        session.midi_devices = r.list<MidiDevice>("midi_devices", read_midi_device);
        return session;
    });
}

nlohmann::json write_json(const ChannelStrip& channel) {
    return {
        {"entity_id", channel.entity_id},
        {"revision", channel.revision},
        {"participant_id", channel.participant_id},
        {"name", channel.name},
        {"short_id", channel.short_id},
        {"connection_state", enum_json(channel.connection_state)},
        {"signal_state", enum_json(channel.signal_state)},
        {"send_muted", channel.send_muted},
        {"channel_muted", channel.channel_muted},
        {"gain_db", nullable(channel.gain_db)},
        {"error_code", enum_json(channel.error_code)},
        {"source_kind", enum_json(channel.source_kind)},
        {"channel_count", channel.channel_count},
        {"source_number", channel.source_number},
        {"return_muted", channel.return_muted},
    };
}

common::Result<ChannelStrip, DecodeError> read_channel_strip(const nlohmann::json& value) {
    return read_object<ChannelStrip>(value, [](ObjectReader& r) {
        ChannelStrip channel;
        channel.entity_id = r.text("entity_id", kIdentifierRule);
        channel.revision = r.counter("revision");
        channel.participant_id = r.text("participant_id", kIdentifierRule);
        channel.name = r.text("name", kTextRule);
        channel.short_id = r.text("short_id", kTextRule);
        channel.connection_state = r.enumeration<ConnectionState>("connection_state");
        // PENDING の参加者はストリップを持たないので、ストリップの状態としては不正。
        if (channel.connection_state == ConnectionState::kPending) {
            r.fail(DecodeErrorCode::kOutOfRange, "connection_state");
        }
        channel.signal_state = r.nullable_enumeration<SignalState>("signal_state");
        channel.send_muted = r.boolean("send_muted");
        channel.channel_muted = r.boolean("channel_muted");
        channel.gain_db = r.gain("gain_db");
        channel.error_code = r.nullable_enumeration<ErrorCode>("error_code");
        channel.source_kind = r.enumeration<InputSourceKind>("source_kind");
        channel.channel_count = small_count(r, "channel_count", kMaxInputChannels);
        channel.source_number = small_count(r, "source_number", kMaxInputStreams);
        channel.return_muted = r.boolean("return_muted");
        return channel;
    });
}

nlohmann::json write_json(const MasterStrip& master) {
    return {
        {"entity_id", master.entity_id},
        {"revision", master.revision},
        {"gain_db", nullable(master.gain_db)},
        {"master_muted", master.master_muted},
        {"master_mute_reason", enum_json(master.master_mute_reason)},
    };
}

common::Result<MasterStrip, DecodeError> read_master_strip(const nlohmann::json& value) {
    return read_object<MasterStrip>(value, [](ObjectReader& r) {
        MasterStrip master;
        master.entity_id = r.text("entity_id", kIdentifierRule);
        master.revision = r.counter("revision");
        master.gain_db = r.gain("gain_db");
        master.master_muted = r.boolean("master_muted");
        master.master_mute_reason = r.nullable_enumeration<MasterMuteReason>("master_mute_reason");
        return master;
    });
}

nlohmann::json write_json(const PendingParticipant& participant) {
    return {
        {"entity_id", participant.entity_id},
        {"revision", participant.revision},
        {"name", participant.name},
        {"short_id", participant.short_id},
    };
}

common::Result<PendingParticipant, DecodeError> read_pending_participant(
    const nlohmann::json& value) {
    return read_object<PendingParticipant>(value, [](ObjectReader& r) {
        PendingParticipant participant;
        participant.entity_id = r.text("entity_id", kIdentifierRule);
        participant.revision = r.counter("revision");
        participant.name = r.text("name", kTextRule);
        participant.short_id = r.text("short_id", kTextRule);
        return participant;
    });
}

nlohmann::json write_json(const RoutingConfig& config) {
    return {
        {"buses", write_array(config.buses)},
        {"outputs", write_array(config.outputs)},
        {"sends", write_array(config.sends)},
        {"delays", write_array(config.delays)},
        {"input_delays", write_array(config.input_delays)},
        {"inserts", write_array(config.inserts)},
        {"instruments", write_array(config.instruments)},
        {"midi_routes", write_array(config.midi_routes)},
    };
}

common::Result<RoutingConfig, DecodeError> read_routing_config(const nlohmann::json& value) {
    return read_object<RoutingConfig>(value, [](ObjectReader& r) {
        RoutingConfig config;
        config.buses = r.list<RoutingBus>("buses", read_routing_bus);
        config.outputs = r.list<RoutingOutput>("outputs", read_routing_output);
        config.sends = r.list<RoutingSend>("sends", read_routing_send);
        config.delays = r.list<RoutingDelay>("delays", read_routing_delay);
        config.input_delays = r.list<InputDelay>("input_delays", read_input_delay);
        config.inserts = r.list<RoutingInsert>("inserts", read_routing_insert);
        config.instruments = r.list<RoutingInstrument>("instruments", read_routing_instrument);
        config.midi_routes = r.list<RoutingMidiRoute>("midi_routes", read_routing_midi_route);
        return config;
    });
}

nlohmann::json write_json(const RouteLevel& level) {
    return {
        {"entity_id", level.entity_id},
        {"revision", level.revision},
        {"gain_db", nullable(level.gain_db)},
        {"muted", level.muted},
    };
}

common::Result<RouteLevel, DecodeError> read_route_level(const nlohmann::json& value) {
    return read_object<RouteLevel>(value, [](ObjectReader& r) {
        RouteLevel level;
        level.entity_id = r.text("entity_id", kIdentifierRule);
        level.revision = r.counter("revision");
        level.gain_db = r.gain("gain_db");
        level.muted = r.boolean("muted");
        return level;
    });
}

nlohmann::json write_json(const RoutingInfo& routing) {
    return {
        {"entity_id", routing.entity_id},
        {"revision", routing.revision},
        {"applied", write_json(routing.applied)},
        {"feedback_approved", routing.feedback_approved},
        {"staged", routing.staged ? write_json(*routing.staged) : nlohmann::json(nullptr)},
        {"levels", write_array(routing.levels)},
    };
}

common::Result<RoutingInfo, DecodeError> read_routing_info(const nlohmann::json& value) {
    return read_object<RoutingInfo>(value, [](ObjectReader& r) {
        RoutingInfo routing;
        routing.entity_id = r.text("entity_id", kIdentifierRule);
        routing.revision = r.counter("revision");
        routing.applied = r.nested<RoutingConfig>("applied", read_routing_config);
        routing.feedback_approved = r.boolean("feedback_approved");
        routing.staged = r.nullable_nested<StagedRouting>("staged", read_staged_routing);
        routing.levels = r.list<RouteLevel>("levels", read_route_level);
        return routing;
    });
}

nlohmann::json write_json(const ExternalOutputConfig& config) {
    return {
        {"host", config.host},
        {"port", config.port},
        {"source_id", config.source_id},
        {"profile", enum_json(config.profile)},
        {"payload_type", config.payload_type},
        {"crypto_suite", enum_json(config.crypto_suite)},
    };
}

common::Result<ExternalOutputConfig, DecodeError> read_external_output_config(
    const nlohmann::json& value) {
    return read_object<ExternalOutputConfig>(value, [](ObjectReader& r) {
        ExternalOutputConfig config;
        config.host = r.text("host", kHostRule);
        const std::uint64_t port = r.counter("port");
        if (port < 1 || port > std::numeric_limits<std::uint16_t>::max()) {
            r.fail(DecodeErrorCode::kOutOfRange, "port");
        } else {
            config.port = static_cast<std::uint16_t>(port);
        }
        config.source_id = r.text("source_id", kIdentifierRule);
        config.profile = r.enumeration<ExternalOutputProfile>("profile");
        const std::uint64_t payload_type = r.counter("payload_type");
        if (payload_type < kMinExternalOutputPayloadType ||
            payload_type > kMaxExternalOutputPayloadType) {
            r.fail(DecodeErrorCode::kOutOfRange, "payload_type");
        } else {
            config.payload_type = static_cast<std::uint8_t>(payload_type);
        }
        config.crypto_suite = r.enumeration<SrtpSuite>("crypto_suite");
        return config;
    });
}

nlohmann::json write_json(const ExternalOutput& output) {
    return {
        {"entity_id", output.entity_id},       {"revision", output.revision},
        {"config", write_json(output.config)}, {"key_configured", output.key_configured},
        {"state", enum_json(output.state)},    {"last_result", enum_json(output.last_result)},
    };
}

common::Result<ExternalOutput, DecodeError> read_external_output(const nlohmann::json& value) {
    return read_object<ExternalOutput>(value, [](ObjectReader& r) {
        ExternalOutput output;
        output.entity_id = r.text("entity_id", kIdentifierRule);
        output.revision = r.counter("revision");
        output.config = r.nested<ExternalOutputConfig>("config", read_external_output_config);
        output.key_configured = r.boolean("key_configured");
        output.state = r.enumeration<ExternalOutputState>("state");
        output.last_result = r.nullable_enumeration<ExternalOutputResult>("last_result");
        return output;
    });
}

nlohmann::json write_json(const PluginEntry& entry) {
    return {
        {"plugin_id", entry.plugin_id},
        {"name", entry.name},
        {"vendor", entry.vendor},
        {"version", entry.version},
        {"is_instrument", entry.is_instrument},
    };
}

common::Result<PluginEntry, DecodeError> read_plugin_entry(const nlohmann::json& value) {
    return read_object<PluginEntry>(value, [](ObjectReader& r) {
        PluginEntry entry;
        entry.plugin_id = r.text("plugin_id", kPluginIdRule);
        entry.name = r.text("name", kTextRule);
        entry.vendor = r.text("vendor", kTextRule);
        entry.version = r.text("version", kTextRule);
        entry.is_instrument = r.boolean("is_instrument");
        return entry;
    });
}

nlohmann::json write_json(const BlockedPluginFile& file) {
    return {{"path", file.path}, {"reason", enum_json(file.reason)}};
}

common::Result<BlockedPluginFile, DecodeError> read_blocked_plugin_file(
    const nlohmann::json& value) {
    return read_object<BlockedPluginFile>(value, [](ObjectReader& r) {
        BlockedPluginFile file;
        file.path = r.text("path", kTextRule);
        file.reason = r.enumeration<BlockedPluginReason>("reason");
        return file;
    });
}

nlohmann::json write_json(const RecorderConfig& config) {
    nlohmann::json sources = nlohmann::json::array();
    for (const auto& source : config.sources) {
        sources.push_back(source);
    }
    return {
        {"format", enum_json(config.format)},
        {"folder", config.folder},
        {"sources", std::move(sources)},
    };
}

namespace {

// 録る対象の entity_id の一覧を読む。
common::Result<std::string, DecodeError> read_source_id(const nlohmann::json& value) {
    if (!value.is_string()) {
        return common::make_unexpected(DecodeError{DecodeErrorCode::kWrongType, "sources"});
    }
    const auto& text = value.get_ref<const std::string&>();
    if (!satisfies(text, kIdentifierRule)) {
        return common::make_unexpected(DecodeError{DecodeErrorCode::kOutOfRange, "sources"});
    }
    return text;
}

}  // namespace

common::Result<RecorderConfig, DecodeError> read_recorder_config(const nlohmann::json& value) {
    return read_object<RecorderConfig>(value, [](ObjectReader& r) {
        RecorderConfig config;
        config.format = r.enumeration<RecordingFormat>("format");
        config.folder = r.text("folder", kMediaFolderRule);
        config.sources = r.list<std::string>("sources", read_source_id);
        if (config.sources.size() > kMaxRecordingTracks) {
            r.fail(DecodeErrorCode::kOutOfRange, "sources");
        }
        return config;
    });
}

nlohmann::json write_json(const RecordingTrackInfo& track) {
    return {
        {"source_id", track.source_id},
        {"file_name", track.file_name},
        {"dropped_ms", track.dropped_ms},
    };
}

common::Result<RecordingTrackInfo, DecodeError> read_recording_track_info(
    const nlohmann::json& value) {
    return read_object<RecordingTrackInfo>(value, [](ObjectReader& r) {
        RecordingTrackInfo track;
        track.source_id = r.text("source_id", kIdentifierRule);
        track.file_name = r.text("file_name", kFileNameRule);
        track.dropped_ms = r.counter("dropped_ms");
        return track;
    });
}

nlohmann::json write_json(const Recorder& recorder) {
    return {
        {"entity_id", recorder.entity_id},        {"revision", recorder.revision},
        {"config", write_json(recorder.config)},  {"state", enum_json(recorder.state)},
        {"take", nullable(recorder.take)},        {"elapsed_ms", recorder.elapsed_ms},
        {"tracks", write_array(recorder.tracks)}, {"last_result", enum_json(recorder.last_result)},
    };
}

common::Result<Recorder, DecodeError> read_recorder(const nlohmann::json& value) {
    return read_object<Recorder>(value, [](ObjectReader& r) {
        Recorder recorder;
        recorder.entity_id = r.text("entity_id", kIdentifierRule);
        recorder.revision = r.counter("revision");
        recorder.config = r.nested<RecorderConfig>("config", read_recorder_config);
        recorder.state = r.enumeration<RecorderState>("state");
        recorder.take = r.nullable_text("take", kFileNameRule);
        recorder.elapsed_ms = r.counter("elapsed_ms");
        recorder.tracks = r.list<RecordingTrackInfo>("tracks", read_recording_track_info);
        if (recorder.tracks.size() > kMaxRecordingTracks) {
            r.fail(DecodeErrorCode::kOutOfRange, "tracks");
        }
        recorder.last_result = r.nullable_enumeration<RecorderResult>("last_result");
        return recorder;
    });
}

nlohmann::json write_json(const MediaFile& file) {
    return {{"path", file.path}};
}

common::Result<MediaFile, DecodeError> read_media_file(const nlohmann::json& value) {
    return read_object<MediaFile>(value, [](ObjectReader& r) {
        MediaFile file;
        file.path = r.text("path", kMediaPathRule);
        return file;
    });
}

nlohmann::json write_json(const PluginInsertStatus& status) {
    return {
        {"entity_id", status.entity_id},
        {"state", enum_json(status.state)},
        {"failure", enum_json(status.failure)},
        {"trusted", status.trusted},
    };
}

common::Result<PluginInsertStatus, DecodeError> read_plugin_insert_status(
    const nlohmann::json& value) {
    return read_object<PluginInsertStatus>(value, [](ObjectReader& r) {
        PluginInsertStatus status;
        status.entity_id = r.text("entity_id", kIdentifierRule);
        status.state = r.enumeration<PluginInsertState>("state");
        status.failure = r.nullable_enumeration<PluginInsertFailure>("failure");
        status.trusted = r.boolean("trusted");
        return status;
    });
}

nlohmann::json write_json(const PluginsInfo& plugins) {
    return {
        {"entity_id", plugins.entity_id},
        {"revision", plugins.revision},
        {"scanning", plugins.scanning},
        {"catalog_generation", plugins.catalog_generation},
        {"catalog_size", plugins.catalog_size},
        {"blocked", write_array(plugins.blocked)},
        {"inserts", write_array(plugins.inserts)},
    };
}

common::Result<PluginsInfo, DecodeError> read_plugins_info(const nlohmann::json& value) {
    return read_object<PluginsInfo>(value, [](ObjectReader& r) {
        PluginsInfo plugins;
        plugins.entity_id = r.text("entity_id", kIdentifierRule);
        plugins.revision = r.counter("revision");
        plugins.scanning = r.boolean("scanning");
        plugins.catalog_generation = r.counter("catalog_generation");
        plugins.catalog_size = r.counter("catalog_size");
        plugins.blocked = r.list<BlockedPluginFile>("blocked", read_blocked_plugin_file);
        if (plugins.blocked.size() > kMaxBlockedPluginFiles) {
            r.fail(DecodeErrorCode::kOutOfRange, "blocked");
        }
        plugins.inserts = r.list<PluginInsertStatus>("inserts", read_plugin_insert_status);
        return plugins;
    });
}

nlohmann::json write_json(const MediaPlayer& player) {
    return {
        {"entity_id", player.entity_id},
        {"revision", player.revision},
        {"file", nullable(player.file)},
        {"channels", player.channels},
        {"duration_ms", player.duration_ms},
        {"target", player.target},
        {"transport", enum_json(player.transport)},
        {"position_ms", player.position_ms},
        {"last_result", enum_json(player.last_result)},
    };
}

common::Result<MediaPlayer, DecodeError> read_media_player(const nlohmann::json& value) {
    return read_object<MediaPlayer>(value, [](ObjectReader& r) {
        MediaPlayer player;
        player.entity_id = r.text("entity_id", kIdentifierRule);
        player.revision = r.counter("revision");
        player.file = r.nullable_text("file", kMediaPathRule);
        const std::uint64_t channels = r.counter("channels");
        if (channels > kMaxInputChannels) {
            r.fail(DecodeErrorCode::kOutOfRange, "channels");
        } else {
            player.channels = static_cast<std::uint8_t>(channels);
        }
        player.duration_ms = r.counter("duration_ms");
        player.target = r.text("target", kIdentifierRule);
        player.transport = r.enumeration<MediaTransport>("transport");
        player.position_ms = r.counter("position_ms");
        player.last_result = r.nullable_enumeration<MediaResult>("last_result");
        return player;
    });
}

nlohmann::json write_json(const MixerSnapshot& snapshot) {
    return {
        {"session", write_json(snapshot.session)},
        {"channels", write_array(snapshot.channels)},
        {"master", write_json(snapshot.master)},
        {"pending", write_array(snapshot.pending)},
        {"routing", write_json(snapshot.routing)},
        {"external_output", write_json(snapshot.external_output)},
        {"recorder", write_json(snapshot.recorder)},
        {"media_player", write_json(snapshot.media_player)},
        {"media_library", write_array(snapshot.media_library)},
    };
}

common::Result<MixerSnapshot, DecodeError> read_mixer_snapshot(const nlohmann::json& value) {
    return read_object<MixerSnapshot>(value, [](ObjectReader& r) {
        MixerSnapshot snapshot;
        snapshot.session = r.nested<SessionInfo>("session", read_session_info);
        snapshot.channels = r.list<ChannelStrip>("channels", read_channel_strip);
        snapshot.master = r.nested<MasterStrip>("master", read_master_strip);
        snapshot.pending = r.list<PendingParticipant>("pending", read_pending_participant);
        snapshot.routing = r.nested<RoutingInfo>("routing", read_routing_info);
        snapshot.external_output =
            r.nested<ExternalOutput>("external_output", read_external_output);
        snapshot.recorder = r.nested<Recorder>("recorder", read_recorder);
        snapshot.media_player = r.nested<MediaPlayer>("media_player", read_media_player);
        snapshot.media_library = r.list<MediaFile>("media_library", read_media_file);
        if (snapshot.media_library.size() > kMaxMediaFiles) {
            r.fail(DecodeErrorCode::kOutOfRange, "media_library");
        }
        return snapshot;
    });
}

nlohmann::json write_json(const InputDevice& device) {
    return {
        {"id", device.id},
        {"name", device.name},
    };
}

common::Result<InputDevice, DecodeError> read_input_device(const nlohmann::json& value) {
    return read_object<InputDevice>(value, [](ObjectReader& r) {
        InputDevice device;
        device.id = r.text("id", kDeviceIdRule);
        device.name = r.text("name", kTextRule);
        return device;
    });
}

nlohmann::json write_json(const ClientSnapshot& snapshot) {
    return {
        {"entity_id", snapshot.entity_id},
        {"revision", snapshot.revision},
        {"client_state", enum_json(snapshot.client_state)},
        {"failure_code", enum_json(snapshot.failure_code)},
        {"session_name", nullable(snapshot.session_name)},
        {"input_devices", write_array(snapshot.input_devices)},
        {"selected_input_id", nullable(snapshot.selected_input_id)},
        {"input_missing", snapshot.input_missing},
        {"send_muted", snapshot.send_muted},
        {"send_level_db", snapshot.send_level_db},
        {"return_muted", snapshot.return_muted},
        {"input_channels", snapshot.input_channels},
        {"app_audio", snapshot.app_audio},
        {"output_devices", write_array(snapshot.output_devices)},
        {"selected_output_id", nullable(snapshot.selected_output_id)},
        {"output_missing", snapshot.output_missing},
        {"midi_inputs", write_array(snapshot.midi_inputs)},
        {"selected_midi_input_id", nullable(snapshot.selected_midi_input_id)},
        {"midi_input_missing", snapshot.midi_input_missing},
    };
}

common::Result<ClientSnapshot, DecodeError> read_client_snapshot(const nlohmann::json& value) {
    return read_object<ClientSnapshot>(value, [](ObjectReader& r) {
        ClientSnapshot snapshot;
        snapshot.entity_id = r.text("entity_id", kIdentifierRule);
        snapshot.revision = r.counter("revision");
        snapshot.client_state = r.enumeration<ClientState>("client_state");
        snapshot.failure_code = r.nullable_enumeration<ErrorCode>("failure_code");
        snapshot.session_name = r.nullable_text("session_name", kTextRule);
        snapshot.input_devices = r.list<InputDevice>("input_devices", read_input_device);
        snapshot.selected_input_id = r.nullable_text("selected_input_id", kDeviceIdRule);
        snapshot.input_missing = r.boolean("input_missing");
        snapshot.send_muted = r.boolean("send_muted");
        snapshot.send_level_db = r.number("send_level_db", kMinFiniteGainDb, kMaxGainDb);
        snapshot.return_muted = r.boolean("return_muted");
        snapshot.input_channels = small_count(r, "input_channels", kMaxInputChannels);
        snapshot.app_audio = r.boolean("app_audio");
        snapshot.output_devices = r.list<OutputDevice>("output_devices", read_output_device);
        snapshot.selected_output_id = r.nullable_text("selected_output_id", kDeviceIdRule);
        snapshot.output_missing = r.boolean("output_missing");
        snapshot.midi_inputs = r.list<MidiDevice>("midi_inputs", read_midi_device);
        snapshot.selected_midi_input_id =
            r.nullable_text("selected_midi_input_id", kMidiDeviceIdRule);
        snapshot.midi_input_missing = r.boolean("midi_input_missing");
        return snapshot;
    });
}

nlohmann::json write_json(const UpdateInfo& update) {
    return {
        {"entity_id", update.entity_id},
        {"revision", update.revision},
        {"state", enum_json(update.state)},
        {"available_version", nullable(update.available_version)},
        {"last_check", enum_json(update.last_check)},
    };
}

common::Result<UpdateInfo, DecodeError> read_update_info(const nlohmann::json& value) {
    return read_object<UpdateInfo>(value, [](ObjectReader& r) {
        UpdateInfo update;
        update.entity_id = r.text("entity_id", kIdentifierRule);
        update.revision = r.counter("revision");
        update.state = r.enumeration<UpdateState>("state");
        update.available_version = r.nullable_text("available_version", kTextRule);
        update.last_check = r.nullable_enumeration<UpdateCheckResult>("last_check");
        return update;
    });
}

nlohmann::json write_json(const DiagnosticsInfo& diagnostics) {
    return {
        {"entity_id", diagnostics.entity_id},
        {"revision", diagnostics.revision},
        {"state", enum_json(diagnostics.state)},
    };
}

common::Result<DiagnosticsInfo, DecodeError> read_diagnostics_info(const nlohmann::json& value) {
    return read_object<DiagnosticsInfo>(value, [](ObjectReader& r) {
        DiagnosticsInfo diagnostics;
        diagnostics.entity_id = r.text("entity_id", kIdentifierRule);
        diagnostics.revision = r.counter("revision");
        diagnostics.state = r.enumeration<DiagnosticsState>("state");
        return diagnostics;
    });
}

}  // namespace vocroz::control_protocol::wire
