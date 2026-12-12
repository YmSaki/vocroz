// SPDX-License-Identifier: AGPL-3.0-only
//
// メッセージの C++ の型と、JSON の type に書く種別の名前の対応。
// 種別の名前はここにだけ書き、エンコードとデコードの両方がこれを引く。
#pragma once

#include <cstddef>
#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include "vocroz/control_protocol/commands.h"
#include "vocroz/control_protocol/events.h"

namespace vocroz::control_protocol::wire {

/// メッセージの型ごとの種別の名前。メッセージでない型は空で、使うと static_assert で止まる。
template <typename T>
inline constexpr std::string_view kMessageType{};

// UI からエンジンへ。
template <>
inline constexpr std::string_view kMessageType<Hello> = "hello";
template <>
inline constexpr std::string_view kMessageType<SetGain> = "set_gain";
template <>
inline constexpr std::string_view kMessageType<CreateSession> = "create_session";
template <>
inline constexpr std::string_view kMessageType<EndSession> = "end_session";
template <>
inline constexpr std::string_view kMessageType<SetChannelMute> = "set_channel_mute";
template <>
inline constexpr std::string_view kMessageType<SetMasterMute> = "set_master_mute";
template <>
inline constexpr std::string_view kMessageType<ApproveParticipant> = "approve_participant";
template <>
inline constexpr std::string_view kMessageType<RejectParticipant> = "reject_participant";
template <>
inline constexpr std::string_view kMessageType<RemoveStrip> = "remove_strip";
template <>
inline constexpr std::string_view kMessageType<Join> = "join";
template <>
inline constexpr std::string_view kMessageType<Leave> = "leave";
template <>
inline constexpr std::string_view kMessageType<SelectInput> = "select_input";
template <>
inline constexpr std::string_view kMessageType<SetSendMute> = "set_send_mute";
template <>
inline constexpr std::string_view kMessageType<SelectMidiInput> = "select_midi_input";
template <>
inline constexpr std::string_view kMessageType<StageRouting> = "stage_routing";
template <>
inline constexpr std::string_view kMessageType<CommitRouting> = "commit_routing";
template <>
inline constexpr std::string_view kMessageType<DiscardRouting> = "discard_routing";
template <>
inline constexpr std::string_view kMessageType<SetRouteMute> = "set_route_mute";
template <>
inline constexpr std::string_view kMessageType<SelectOutput> = "select_output";
template <>
inline constexpr std::string_view kMessageType<SetReturnMute> = "set_return_mute";
template <>
inline constexpr std::string_view kMessageType<SetInputChannels> = "set_input_channels";
template <>
inline constexpr std::string_view kMessageType<SetAppAudio> = "set_app_audio";
template <>
inline constexpr std::string_view kMessageType<SetLatencyTarget> = "set_latency_target";

template <>
inline constexpr std::string_view kMessageType<SetExternalOutputConfig> =
    "set_external_output_config";
template <>
inline constexpr std::string_view kMessageType<SetExternalOutputKey> = "set_external_output_key";
template <>
inline constexpr std::string_view kMessageType<SetExternalOutputRunning> =
    "set_external_output_running";
template <>
inline constexpr std::string_view kMessageType<TestExternalOutput> = "test_external_output";
template <>
inline constexpr std::string_view kMessageType<RescanPlugins> = "rescan_plugins";
template <>
inline constexpr std::string_view kMessageType<OpenPluginEditor> = "open_plugin_editor";
template <>
inline constexpr std::string_view kMessageType<MidiPanic> = "midi_panic";
template <>
inline constexpr std::string_view kMessageType<ReloadPlugin> = "reload_plugin";
template <>
inline constexpr std::string_view kMessageType<SetPluginTrusted> = "set_plugin_trusted";
template <>
inline constexpr std::string_view kMessageType<SetRecorderConfig> = "set_recorder_config";
template <>
inline constexpr std::string_view kMessageType<SetRecording> = "set_recording";
template <>
inline constexpr std::string_view kMessageType<LoadMedia> = "load_media";
template <>
inline constexpr std::string_view kMessageType<SetMediaTransport> = "set_media_transport";
template <>
inline constexpr std::string_view kMessageType<SeekMedia> = "seek_media";
template <>
inline constexpr std::string_view kMessageType<SetMediaTarget> = "set_media_target";
template <>
inline constexpr std::string_view kMessageType<RefreshMediaLibrary> = "refresh_media_library";
template <>
inline constexpr std::string_view kMessageType<RevokeInvite> = "revoke_invite";
template <>
inline constexpr std::string_view kMessageType<AddVideoSource> = "add_video_source";
template <>
inline constexpr std::string_view kMessageType<SetVideoSource> = "set_video_source";
template <>
inline constexpr std::string_view kMessageType<RemoveVideoSource> = "remove_video_source";
template <>
inline constexpr std::string_view kMessageType<AddVideoScene> = "add_video_scene";
template <>
inline constexpr std::string_view kMessageType<SetVideoScene> = "set_video_scene";
template <>
inline constexpr std::string_view kMessageType<RemoveVideoScene> = "remove_video_scene";
template <>
inline constexpr std::string_view kMessageType<SetProgramScene> = "set_program_scene";
template <>
inline constexpr std::string_view kMessageType<SetVideoCanvas> = "set_video_canvas";
template <>
inline constexpr std::string_view kMessageType<SetVideoLayerGeometry> = "set_video_layer_geometry";
template <>
inline constexpr std::string_view kMessageType<SetVideoPreview> = "set_video_preview";
template <>
inline constexpr std::string_view kMessageType<RestartVideoProcess> = "restart_video_process";
template <>
inline constexpr std::string_view kMessageType<SetVideoRecording> = "set_video_recording";
template <>
inline constexpr std::string_view kMessageType<CheckUpdate> = "check_update";
template <>
inline constexpr std::string_view kMessageType<ApplyUpdate> = "apply_update";
template <>
inline constexpr std::string_view kMessageType<SetVideoOutputConfig> = "set_video_output_config";
template <>
inline constexpr std::string_view kMessageType<SetVideoOutputPassphrase> =
    "set_video_output_passphrase";
template <>
inline constexpr std::string_view kMessageType<SetVideoOutputRunning> = "set_video_output_running";
template <>
inline constexpr std::string_view kMessageType<TestVideoOutput> = "test_video_output";
template <>
inline constexpr std::string_view kMessageType<CreateDiagnosticReport> = "create_diagnostic_report";
// エンジンから UI へ。
template <>
inline constexpr std::string_view kMessageType<MixerSnapshotEvent> = "mixer_snapshot";
template <>
inline constexpr std::string_view kMessageType<ClientSnapshotEvent> = "client_snapshot";
template <>
inline constexpr std::string_view kMessageType<SessionUpdated> = "session_updated";
template <>
inline constexpr std::string_view kMessageType<ChannelUpdated> = "channel_updated";
template <>
inline constexpr std::string_view kMessageType<ChannelRemoved> = "channel_removed";
template <>
inline constexpr std::string_view kMessageType<MasterUpdated> = "master_updated";
template <>
inline constexpr std::string_view kMessageType<PendingUpdated> = "pending_updated";
template <>
inline constexpr std::string_view kMessageType<ClientUpdated> = "client_updated";
template <>
inline constexpr std::string_view kMessageType<RoutingUpdated> = "routing_updated";
template <>
inline constexpr std::string_view kMessageType<RouteLevelUpdated> = "route_level_updated";
template <>
inline constexpr std::string_view kMessageType<ExternalOutputUpdated> = "external_output_updated";
template <>
inline constexpr std::string_view kMessageType<PluginsUpdated> = "plugins_updated";
template <>
inline constexpr std::string_view kMessageType<PluginCatalogPage> = "plugin_catalog_page";
template <>
inline constexpr std::string_view kMessageType<RecorderUpdated> = "recorder_updated";
template <>
inline constexpr std::string_view kMessageType<MediaPlayerUpdated> = "media_player_updated";
template <>
inline constexpr std::string_view kMessageType<MediaLibraryUpdated> = "media_library_updated";
template <>
inline constexpr std::string_view kMessageType<UpdateUpdated> = "update_updated";
template <>
inline constexpr std::string_view kMessageType<DiagnosticsUpdated> = "diagnostics_updated";
template <>
inline constexpr std::string_view kMessageType<Ack> = "ack";
template <>
inline constexpr std::string_view kMessageType<Reject> = "reject";
template <>
inline constexpr std::string_view kMessageType<GainAck> = "gain_ack";
template <>
inline constexpr std::string_view kMessageType<Meters> = "meters";
template <>
inline constexpr std::string_view kMessageType<LinkStats> = "link_stats";
template <>
inline constexpr std::string_view kMessageType<Notice> = "notice";
template <>
inline constexpr std::string_view kMessageType<InviteReceived> = "invite_received";
template <>
inline constexpr std::string_view kMessageType<VideoUpdated> = "video_updated";
template <>
inline constexpr std::string_view kMessageType<VideoSourceUpdated> = "video_source_updated";
template <>
inline constexpr std::string_view kMessageType<VideoSourceRemoved> = "video_source_removed";
template <>
inline constexpr std::string_view kMessageType<VideoSceneUpdated> = "video_scene_updated";
template <>
inline constexpr std::string_view kMessageType<VideoSceneRemoved> = "video_scene_removed";
template <>
inline constexpr std::string_view kMessageType<VideoLayerGeometryAck> = "video_layer_geometry_ack";
template <>
inline constexpr std::string_view kMessageType<VideoProcessUpdated> = "video_process_updated";
template <>
inline constexpr std::string_view kMessageType<VideoRecorderUpdated> = "video_recorder_updated";
template <>
inline constexpr std::string_view kMessageType<VideoPreview> = "video_preview";
template <>
inline constexpr std::string_view kMessageType<EngineLost> = "engine_lost";
template <>
inline constexpr std::string_view kMessageType<VideoOutputUpdated> = "video_output_updated";

/// 値の型の種別の名前を返す。
template <typename T>
[[nodiscard]] constexpr std::string_view type_name_of(const T& /*value*/) noexcept {
    static_assert(!kMessageType<T>.empty(), "kMessageType の特殊化がない");
    return kMessageType<T>;
}

namespace dispatch {

template <typename Variant, typename Read, std::size_t... I>
std::optional<Variant> read_alternative(std::string_view type, Read& read,
                                        std::index_sequence<I...> /*indices*/) {
    static_assert((!kMessageType<std::variant_alternative_t<I, Variant>>.empty() && ...),
                  "kMessageType の特殊化がない");
    std::optional<Variant> result;
    // 種別の名前が一致した型だけを read で読む。一致したら以降の型は試さない。
    (void)((type == kMessageType<std::variant_alternative_t<I, Variant>>
                ? (result.emplace(
                       read(std::type_identity<std::variant_alternative_t<I, Variant>>{})),
                   true)
                : false) ||
           ...);
    return result;
}

}  // namespace dispatch

/// Variant の型のうち、種別の名前が type と一致するものを read で読む。
/// @param read `T(std::type_identity<T>)` の関数。Variant の各型 T について呼び出せること
/// @return 読んだ値。どの型の名前とも一致しなければ std::nullopt
template <typename Variant, typename Read>
[[nodiscard]] std::optional<Variant> read_alternative(std::string_view type, Read read) {
    return dispatch::read_alternative<Variant>(
        type, read, std::make_index_sequence<std::variant_size_v<Variant>>{});
}

}  // namespace vocroz::control_protocol::wire
