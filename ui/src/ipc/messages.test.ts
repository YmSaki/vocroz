// SPDX-License-Identifier: AGPL-3.0-only
// messages.ts の型が、スキーマの正本（modules/control-protocol）と同じ形を表していることを確かめる。
//
// C++ のテストと同じ全メッセージの JSON の例（modules/control-protocol/tests/data/）を読み、
// 種別、フィールド名、状態の正規名がこのファイルの型の定義と一致することを実行時に確かめる。
// 型の側の一覧は Record<keyof T, true> で書くので、型にフィールドを足したのに一覧を直し忘れると型検査で止まる
// （docs/adr/0015-control-protocol-messages.md）。

import { describe, expect, it } from "vitest";
import engineToUiExamples from "../../../modules/control-protocol/tests/data/engine_to_ui.json";
import uiToEngineExamples from "../../../modules/control-protocol/tests/data/ui_to_engine.json";
import { ClientStore } from "../state/client-store";
import { MixerStore } from "../state/mixer-store";
import type {
  ChannelStrip,
  ClientSnapshot,
  ClientState,
  ConnectionState,
  EngineToUiMessage,
  ErrorCode,
  ExternalOutput,
  ExternalOutputConfig,
  ExternalOutputProfile,
  ExternalOutputResult,
  ExternalOutputState,
  InputDelay,
  InputDevice,
  LinkStat,
  MasterMuteReason,
  MasterStrip,
  BusKind,
  BlockedPluginFile,
  BlockedPluginReason,
  PluginEntry,
  PluginInsertFailure,
  PluginInsertState,
  PluginInsertStatus,
  PluginsInfo,
  InputSourceKind,
  MediaFile,
  VideoOutput,
  VideoOutputConfig,
  VideoOutputKeyLength,
  VideoOutputResult,
  VideoOutputState,
  VideoProcessState,
  VideoRecorder,
  VideoRecorderResult,
  VideoRecorderState,
  MediaPlayer,
  MediaResult,
  MediaTransport,
  MixerSnapshot,
  OutputDevice,
  OutputDeviceState,
  PendingParticipant,
  Recorder,
  RecorderConfig,
  RecorderResult,
  RecorderState,
  RecordingFormat,
  RecordingTrackInfo,
  RouteLevel,
  RoutingBus,
  RoutingCheck,
  RoutingConfig,
  RoutingDelay,
  RoutingInfo,
  RoutingIssue,
  RoutingInstrument,
  RoutingMidiRoute,
  MidiDevice,
  MidiSourceKind,
  RoutingOutput,
  RoutingSend,
  SendTap,
  StagedRouting,
  SessionInfo,
  SessionState,
  SignalState,
  SrtpSuite,
  UiToEngineMessage,
  VideoCanvas,
  VideoInfo,
  VideoLayer,
  VideoLayerGeometry,
  VideoScene,
  VideoSceneConfig,
  VideoSource,
  VideoSourceConfig,
  VideoSourceKind,
  VideoSourceStatus,
  UpdateCheckResult,
  UpdateInfo,
  DiagnosticsInfo,
  DiagnosticsState,
  UpdateState,
} from "./messages";

/** T のすべてのキー。過不足があれば型検査で止まる。 */
function keysOf<T>(keys: Record<keyof T, true>): string[] {
  return Object.keys(keys).sort();
}

type EngineMessageOf<K extends EngineToUiMessage["type"]> = Extract<EngineToUiMessage, { type: K }>;
type UiMessageOf<K extends UiToEngineMessage["type"]> = Extract<UiToEngineMessage, { type: K }>;

const kDiscreteKeys = {
  type: true,
  request_id: true,
  entity_id: true,
  expected_revision: true,
} as const;

/** UI からエンジンへの種別ごとのフィールド。 */
const kUiMessageKeys: { [K in UiToEngineMessage["type"]]: string[] } = {
  hello: keysOf<UiMessageOf<"hello">>({ type: true }),
  set_gain: keysOf<UiMessageOf<"set_gain">>({
    type: true,
    entity_id: true,
    seq: true,
    gain_db: true,
    origin: true,
  }),
  create_session: keysOf<UiMessageOf<"create_session">>(kDiscreteKeys),
  revoke_invite: keysOf<UiMessageOf<"revoke_invite">>(kDiscreteKeys),
  end_session: keysOf<UiMessageOf<"end_session">>(kDiscreteKeys),
  set_channel_mute: keysOf<UiMessageOf<"set_channel_mute">>({ ...kDiscreteKeys, muted: true }),
  set_master_mute: keysOf<UiMessageOf<"set_master_mute">>({ ...kDiscreteKeys, muted: true }),
  approve_participant: keysOf<UiMessageOf<"approve_participant">>(kDiscreteKeys),
  reject_participant: keysOf<UiMessageOf<"reject_participant">>(kDiscreteKeys),
  remove_strip: keysOf<UiMessageOf<"remove_strip">>(kDiscreteKeys),
  join: keysOf<UiMessageOf<"join">>({ ...kDiscreteKeys, invite: true }),
  leave: keysOf<UiMessageOf<"leave">>(kDiscreteKeys),
  select_input: keysOf<UiMessageOf<"select_input">>({ ...kDiscreteKeys, device_id: true }),
  select_midi_input: keysOf<UiMessageOf<"select_midi_input">>({
    ...kDiscreteKeys,
    device_id: true,
  }),
  select_output: keysOf<UiMessageOf<"select_output">>({ ...kDiscreteKeys, device_id: true }),
  set_send_mute: keysOf<UiMessageOf<"set_send_mute">>({ ...kDiscreteKeys, muted: true }),
  set_input_channels: keysOf<UiMessageOf<"set_input_channels">>({
    ...kDiscreteKeys,
    channels: true,
  }),
  set_app_audio: keysOf<UiMessageOf<"set_app_audio">>({ ...kDiscreteKeys, enabled: true }),
  stage_routing: keysOf<UiMessageOf<"stage_routing">>({ ...kDiscreteKeys, config: true }),
  commit_routing: keysOf<UiMessageOf<"commit_routing">>({
    ...kDiscreteKeys,
    approve_feedback: true,
  }),
  discard_routing: keysOf<UiMessageOf<"discard_routing">>(kDiscreteKeys),
  set_route_mute: keysOf<UiMessageOf<"set_route_mute">>({ ...kDiscreteKeys, muted: true }),
  set_return_mute: keysOf<UiMessageOf<"set_return_mute">>({ ...kDiscreteKeys, muted: true }),
  set_latency_target: keysOf<UiMessageOf<"set_latency_target">>({
    ...kDiscreteKeys,
    target_ms: true,
  }),
  set_external_output_config: keysOf<UiMessageOf<"set_external_output_config">>({
    ...kDiscreteKeys,
    config: true,
  }),
  set_external_output_key: keysOf<UiMessageOf<"set_external_output_key">>({
    ...kDiscreteKeys,
    key: true,
  }),
  set_external_output_running: keysOf<UiMessageOf<"set_external_output_running">>({
    ...kDiscreteKeys,
    running: true,
  }),
  test_external_output: keysOf<UiMessageOf<"test_external_output">>(kDiscreteKeys),
  rescan_plugins: keysOf<UiMessageOf<"rescan_plugins">>(kDiscreteKeys),
  open_plugin_editor: keysOf<UiMessageOf<"open_plugin_editor">>({
    ...kDiscreteKeys,
    insert_id: true,
  }),
  reload_plugin: keysOf<UiMessageOf<"reload_plugin">>({
    ...kDiscreteKeys,
    insert_id: true,
  }),
  set_plugin_trusted: keysOf<UiMessageOf<"set_plugin_trusted">>({
    ...kDiscreteKeys,
    plugin_id: true,
    trusted: true,
  }),
  midi_panic: keysOf<UiMessageOf<"midi_panic">>(kDiscreteKeys),
  set_recorder_config: keysOf<UiMessageOf<"set_recorder_config">>({
    ...kDiscreteKeys,
    config: true,
  }),
  set_recording: keysOf<UiMessageOf<"set_recording">>({ ...kDiscreteKeys, recording: true }),
  load_media: keysOf<UiMessageOf<"load_media">>({ ...kDiscreteKeys, path: true }),
  set_media_transport: keysOf<UiMessageOf<"set_media_transport">>({
    ...kDiscreteKeys,
    transport: true,
  }),
  seek_media: keysOf<UiMessageOf<"seek_media">>({ ...kDiscreteKeys, position_ms: true }),
  set_media_target: keysOf<UiMessageOf<"set_media_target">>({ ...kDiscreteKeys, target: true }),
  refresh_media_library: keysOf<UiMessageOf<"refresh_media_library">>(kDiscreteKeys),
  add_video_source: keysOf<UiMessageOf<"add_video_source">>({
    ...kDiscreteKeys,
    source_id: true,
    config: true,
  }),
  set_video_source: keysOf<UiMessageOf<"set_video_source">>({ ...kDiscreteKeys, config: true }),
  remove_video_source: keysOf<UiMessageOf<"remove_video_source">>(kDiscreteKeys),
  add_video_scene: keysOf<UiMessageOf<"add_video_scene">>({
    ...kDiscreteKeys,
    scene_id: true,
    config: true,
  }),
  set_video_scene: keysOf<UiMessageOf<"set_video_scene">>({ ...kDiscreteKeys, config: true }),
  remove_video_scene: keysOf<UiMessageOf<"remove_video_scene">>(kDiscreteKeys),
  set_program_scene: keysOf<UiMessageOf<"set_program_scene">>({ ...kDiscreteKeys, scene_id: true }),
  set_video_canvas: keysOf<UiMessageOf<"set_video_canvas">>({ ...kDiscreteKeys, canvas: true }),
  set_video_preview: keysOf<UiMessageOf<"set_video_preview">>({ ...kDiscreteKeys, enabled: true }),
  restart_video_process: keysOf<UiMessageOf<"restart_video_process">>(kDiscreteKeys),
  set_video_recording: keysOf<UiMessageOf<"set_video_recording">>({
    ...kDiscreteKeys,
    recording: true,
  }),
  set_video_layer_geometry: keysOf<UiMessageOf<"set_video_layer_geometry">>({
    type: true,
    entity_id: true,
    seq: true,
    geometry: true,
    origin: true,
  }),
  check_update: keysOf<UiMessageOf<"check_update">>(kDiscreteKeys),
  apply_update: keysOf<UiMessageOf<"apply_update">>(kDiscreteKeys),
  set_video_output_config: keysOf<UiMessageOf<"set_video_output_config">>({
    ...kDiscreteKeys,
    config: true,
  }),
  set_video_output_passphrase: keysOf<UiMessageOf<"set_video_output_passphrase">>({
    ...kDiscreteKeys,
    passphrase: true,
  }),
  set_video_output_running: keysOf<UiMessageOf<"set_video_output_running">>({
    ...kDiscreteKeys,
    running: true,
  }),
  test_video_output: keysOf<UiMessageOf<"test_video_output">>(kDiscreteKeys),
  create_diagnostic_report: keysOf<UiMessageOf<"create_diagnostic_report">>(kDiscreteKeys),
};

/** エンジンから UI への種別ごとのフィールド。 */
const kEngineMessageKeys: { [K in EngineToUiMessage["type"]]: string[] } = {
  mixer_snapshot: keysOf<EngineMessageOf<"mixer_snapshot">>({ type: true, snapshot: true }),
  client_snapshot: keysOf<EngineMessageOf<"client_snapshot">>({ type: true, snapshot: true }),
  session_updated: keysOf<EngineMessageOf<"session_updated">>({ type: true, session: true }),
  channel_updated: keysOf<EngineMessageOf<"channel_updated">>({ type: true, channel: true }),
  channel_removed: keysOf<EngineMessageOf<"channel_removed">>({ type: true, entity_id: true }),
  master_updated: keysOf<EngineMessageOf<"master_updated">>({ type: true, master: true }),
  pending_updated: keysOf<EngineMessageOf<"pending_updated">>({ type: true, pending: true }),
  client_updated: keysOf<EngineMessageOf<"client_updated">>({ type: true, client: true }),
  routing_updated: keysOf<EngineMessageOf<"routing_updated">>({ type: true, routing: true }),
  route_level_updated: keysOf<EngineMessageOf<"route_level_updated">>({ type: true, level: true }),
  external_output_updated: keysOf<EngineMessageOf<"external_output_updated">>({
    type: true,
    external_output: true,
  }),
  plugins_updated: keysOf<EngineMessageOf<"plugins_updated">>({ type: true, plugins: true }),
  plugin_catalog_page: keysOf<EngineMessageOf<"plugin_catalog_page">>({
    type: true,
    generation: true,
    offset: true,
    plugins: true,
  }),
  recorder_updated: keysOf<EngineMessageOf<"recorder_updated">>({ type: true, recorder: true }),
  media_player_updated: keysOf<EngineMessageOf<"media_player_updated">>({
    type: true,
    media_player: true,
  }),
  media_library_updated: keysOf<EngineMessageOf<"media_library_updated">>({
    type: true,
    files: true,
  }),
  video_updated: keysOf<EngineMessageOf<"video_updated">>({ type: true, video: true }),
  video_source_updated: keysOf<EngineMessageOf<"video_source_updated">>({
    type: true,
    source: true,
  }),
  video_source_removed: keysOf<EngineMessageOf<"video_source_removed">>({
    type: true,
    entity_id: true,
  }),
  video_scene_updated: keysOf<EngineMessageOf<"video_scene_updated">>({ type: true, scene: true }),
  video_scene_removed: keysOf<EngineMessageOf<"video_scene_removed">>({
    type: true,
    entity_id: true,
  }),
  video_layer_geometry_ack: keysOf<EngineMessageOf<"video_layer_geometry_ack">>({
    type: true,
    entity_id: true,
    seq: true,
    applied_revision: true,
    origin: true,
  }),
  update_updated: keysOf<EngineMessageOf<"update_updated">>({ type: true, update: true }),
  diagnostics_updated: keysOf<EngineMessageOf<"diagnostics_updated">>({
    type: true,
    diagnostics: true,
  }),
  ack: keysOf<EngineMessageOf<"ack">>({ type: true, request_id: true, applied_revision: true }),
  reject: keysOf<EngineMessageOf<"reject">>({ type: true, request_id: true, error_code: true }),
  gain_ack: keysOf<EngineMessageOf<"gain_ack">>({
    type: true,
    entity_id: true,
    seq: true,
    applied_revision: true,
    origin: true,
  }),
  meters: keysOf<EngineMessageOf<"meters">>({ type: true, levels: true }),
  link_stats: keysOf<EngineMessageOf<"link_stats">>({ type: true, stats: true }),
  notice: keysOf<EngineMessageOf<"notice">>({
    type: true,
    severity: true,
    code: true,
    params: true,
  }),
  invite_received: keysOf<EngineMessageOf<"invite_received">>({ type: true, invite: true }),
  video_process_updated: keysOf<EngineMessageOf<"video_process_updated">>({
    type: true,
    state: true,
  }),
  video_preview: keysOf<EngineMessageOf<"video_preview">>({ type: true, jpeg: true }),
  video_recorder_updated: keysOf<EngineMessageOf<"video_recorder_updated">>({
    type: true,
    recorder: true,
  }),
  engine_lost: keysOf<EngineMessageOf<"engine_lost">>({ type: true }),
  video_output_updated: keysOf<EngineMessageOf<"video_output_updated">>({
    type: true,
    output: true,
  }),
};

const kSessionKeys = keysOf<SessionInfo>({
  entity_id: true,
  revision: true,
  name: true,
  state: true,
  error_code: true,
  invite_url: true,
  output_device_state: true,
  output_device_name: true,
  output_device_id: true,
  output_devices: true,
  latency_target_ms: true,
  midi_devices: true,
});
const kMidiDeviceKeys = keysOf<MidiDevice>({ id: true, name: true });
const kChannelKeys = keysOf<ChannelStrip>({
  entity_id: true,
  revision: true,
  participant_id: true,
  name: true,
  short_id: true,
  connection_state: true,
  signal_state: true,
  send_muted: true,
  channel_muted: true,
  gain_db: true,
  error_code: true,
  source_kind: true,
  channel_count: true,
  source_number: true,
  return_muted: true,
});
const kMasterKeys = keysOf<MasterStrip>({
  entity_id: true,
  revision: true,
  gain_db: true,
  master_muted: true,
  master_mute_reason: true,
});
const kPendingKeys = keysOf<PendingParticipant>({
  entity_id: true,
  revision: true,
  name: true,
  short_id: true,
});
const kMixerSnapshotKeys = keysOf<MixerSnapshot>({
  session: true,
  channels: true,
  master: true,
  pending: true,
  routing: true,
  external_output: true,
  recorder: true,
  media_player: true,
  media_library: true,
});
const kRecorderKeys = keysOf<Recorder>({
  entity_id: true,
  revision: true,
  config: true,
  state: true,
  take: true,
  elapsed_ms: true,
  tracks: true,
  last_result: true,
});
const kRecorderConfigKeys = keysOf<RecorderConfig>({ format: true, folder: true, sources: true });
const kRecordingTrackKeys = keysOf<RecordingTrackInfo>({
  source_id: true,
  file_name: true,
  dropped_ms: true,
});
const kMediaPlayerKeys = keysOf<MediaPlayer>({
  entity_id: true,
  revision: true,
  file: true,
  channels: true,
  duration_ms: true,
  target: true,
  transport: true,
  position_ms: true,
  last_result: true,
});
const kMediaFileKeys = keysOf<MediaFile>({ path: true });
const kExternalOutputKeys = keysOf<ExternalOutput>({
  entity_id: true,
  revision: true,
  config: true,
  key_configured: true,
  state: true,
  last_result: true,
});
const kExternalOutputConfigKeys = keysOf<ExternalOutputConfig>({
  host: true,
  port: true,
  source_id: true,
  profile: true,
  payload_type: true,
  crypto_suite: true,
});
const kPluginsKeys = keysOf<PluginsInfo>({
  entity_id: true,
  revision: true,
  scanning: true,
  catalog_generation: true,
  catalog_size: true,
  blocked: true,
  inserts: true,
});
const kBlockedPluginFileKeys = keysOf<BlockedPluginFile>({ path: true, reason: true });
const kPluginInsertStatusKeys = keysOf<PluginInsertStatus>({
  entity_id: true,
  state: true,
  failure: true,
  trusted: true,
});
const kPluginEntryKeys = keysOf<PluginEntry>({
  plugin_id: true,
  name: true,
  vendor: true,
  version: true,
  is_instrument: true,
});
const kRoutingKeys = keysOf<RoutingInfo>({
  entity_id: true,
  revision: true,
  applied: true,
  feedback_approved: true,
  staged: true,
  levels: true,
});
const kRoutingConfigKeys = keysOf<RoutingConfig>({
  buses: true,
  outputs: true,
  sends: true,
  delays: true,
  input_delays: true,
  inserts: true,
  instruments: true,
  midi_routes: true,
});
const kRoutingInstrumentKeys = keysOf<RoutingInstrument>({
  entity_id: true,
  name: true,
  plugin_id: true,
  target: true,
});
const kRoutingMidiRouteKeys = keysOf<RoutingMidiRoute>({
  entity_id: true,
  source_kind: true,
  source_id: true,
  instrument: true,
});
const kRoutingBusKeys = keysOf<RoutingBus>({ entity_id: true, name: true, kind: true });
const kRoutingOutputKeys = keysOf<RoutingOutput>({
  entity_id: true,
  name: true,
  device_channel: true,
});
const kRoutingSendKeys = keysOf<RoutingSend>({ entity_id: true, from: true, to: true, tap: true });
const kRoutingDelayKeys = keysOf<RoutingDelay>({ entity_id: true, delay_ms: true });
const kInputDelayKeys = keysOf<InputDelay>({ strip_id: true, delay_ms: true });
const kStagedKeys = keysOf<StagedRouting>({ config: true, check: true });
const kCheckKeys = keysOf<RoutingCheck>({
  issue: true,
  issue_entity_id: true,
  looped_entity_ids: true,
  needs_approval: true,
});
const kRouteLevelKeys = keysOf<RouteLevel>({
  entity_id: true,
  revision: true,
  gain_db: true,
  muted: true,
});
const kClientKeys = keysOf<ClientSnapshot>({
  entity_id: true,
  revision: true,
  client_state: true,
  failure_code: true,
  session_name: true,
  input_devices: true,
  selected_input_id: true,
  input_missing: true,
  send_muted: true,
  send_level_db: true,
  return_muted: true,
  input_channels: true,
  app_audio: true,
  output_devices: true,
  selected_output_id: true,
  output_missing: true,
  midi_inputs: true,
  selected_midi_input_id: true,
  midi_input_missing: true,
});
const kVideoCanvasKeys = keysOf<VideoCanvas>({ width: true, height: true, fps: true });
const kVideoInfoKeys = keysOf<VideoInfo>({
  entity_id: true,
  revision: true,
  canvas: true,
  program_scene_id: true,
  source_ids: true,
  scene_ids: true,
});
const kVideoRecorderKeys = keysOf<VideoRecorder>({
  entity_id: true,
  revision: true,
  state: true,
  take: true,
  last_result: true,
});
const kVideoOutputConfigKeys = keysOf<VideoOutputConfig>({
  host: true,
  port: true,
  latency_ms: true,
  key_length: true,
  stream_id: true,
});
const kVideoOutputKeys = keysOf<VideoOutput>({
  entity_id: true,
  revision: true,
  config: true,
  passphrase_configured: true,
  state: true,
  last_result: true,
});
const kVideoSourceKeys = keysOf<VideoSource>({
  entity_id: true,
  revision: true,
  config: true,
  status: true,
});
const kVideoSourceConfigKeys = keysOf<VideoSourceConfig>({
  name: true,
  kind: true,
  path: true,
  window_executable: true,
  window_title: true,
  display_device: true,
  capture_cursor: true,
});
const kVideoSceneKeys = keysOf<VideoScene>({ entity_id: true, revision: true, config: true });
const kVideoSceneConfigKeys = keysOf<VideoSceneConfig>({ name: true, layers: true });
const kVideoLayerKeys = keysOf<VideoLayer>({ layer_id: true, source_id: true, geometry: true });
const kVideoLayerGeometryKeys = keysOf<VideoLayerGeometry>({
  x: true,
  y: true,
  width: true,
  height: true,
  crop_left: true,
  crop_top: true,
  crop_right: true,
  crop_bottom: true,
  opacity: true,
});
const kUpdateKeys = keysOf<UpdateInfo>({
  entity_id: true,
  revision: true,
  state: true,
  available_version: true,
  last_check: true,
});
const kDiagnosticsKeys = keysOf<DiagnosticsInfo>({ entity_id: true, revision: true, state: true });
const kInputDeviceKeys = keysOf<InputDevice>({ id: true, name: true });
const kOutputDeviceKeys = keysOf<OutputDevice>({ id: true, name: true });
const kLinkStatKeys = keysOf<LinkStat>({
  jitter_ms: true,
  buffer_ms: true,
  late_ratio: true,
  loss_ratio: true,
});

// 状態の正規名。Record<型, true> なので、型に値を足したのに一覧を直し忘れると型検査で止まる。
const kSessionStates: Record<SessionState, true> = {
  IDLE: true,
  CREATING: true,
  READY: true,
  ACTIVE: true,
  ENDING: true,
  ERROR: true,
};
const kConnectionStates: Record<Exclude<ConnectionState, "PENDING">, true> = {
  CONNECTING: true,
  CONNECTED: true,
  RECONNECTING: true,
  LOST: true,
  FAILED: true,
};
const kSignalStates: Record<SignalState, true> = {
  RECEIVING: true,
  PAUSED: true,
  RESUMING: true,
  NO_SIGNAL: true,
};
const kOutputDeviceStates: Record<OutputDeviceState, true> = { NONE: true, OPEN: true, LOST: true };
const kMasterMuteReasons: Record<MasterMuteReason, true> = { OPERATOR: true, SAFETY: true };
const kClientStates: Record<ClientState, true> = {
  DISCONNECTED: true,
  RESOLVING: true,
  AUTHENTICATING: true,
  WAITING_APPROVAL: true,
  CONNECTING: true,
  CONNECTED: true,
  RECONNECTING: true,
  FAILED: true,
};
const kErrorCodes: Record<ErrorCode, true> = {
  REJECTED: true,
  INVITE_EXPIRED: true,
  INVITE_REVOKED: true,
  INVITE_INVALID: true,
  UNREACHABLE: true,
  RECONNECT_TIMEOUT: true,
  SESSION_ENDED: true,
  REVISION_CONFLICT: true,
  NOT_FOUND: true,
  INVALID_STATE: true,
  ENGINE_ERROR: true,
  DEVICE_UNAVAILABLE: true,
  INVITE_UNVERIFIABLE: true,
  HOST_KEY_MISMATCH: true,
};

const kBusKinds: Record<BusKind, true> = { USER: true, CUE: true };
const kInputSourceKinds: Record<InputSourceKind, true> = { MICROPHONE: true, APP_AUDIO: true };
const kSendTaps: Record<SendTap, true> = { POST_FADER: true, PRE_FADER: true };
const kRoutingIssues: Record<RoutingIssue, true> = {
  INVALID_ID: true,
  DUPLICATE_ID: true,
  TOO_MANY_ITEMS: true,
  UNKNOWN_NODE: true,
  INVALID_SEND: true,
  INVALID_SEND_TAP: true,
  DELAY_OUT_OF_RANGE: true,
  OUTPUT_CHANNEL_OUT_OF_RANGE: true,
  OVERLAPPING_OUTPUTS: true,
  UNDELAYED_LOOP: true,
  UNKNOWN_PLUGIN: true,
  UNSUPPORTED_PLUGIN: true,
  INVALID_MIDI_ROUTE: true,
};
const kMidiSourceKinds: Record<MidiSourceKind, true> = { DEVICE: true, STRIP: true };
const kExternalOutputStates: Record<ExternalOutputState, true> = {
  STOPPED: true,
  RUNNING: true,
  TESTING: true,
};
const kExternalOutputProfiles: Record<ExternalOutputProfile, true> = {
  OPUS_STEREO: true,
  OPUS_MONO: true,
};
const kSrtpSuites: Record<SrtpSuite, true> = {
  AES_CM_128_HMAC_SHA1_80: true,
  AES_CM_128_HMAC_SHA1_32: true,
};
const kExternalOutputResults: Record<ExternalOutputResult, true> = {
  OK: true,
  RESOLVE_FAILED: true,
  SEND_FAILED: true,
};
const kBlockedPluginReasons: Record<BlockedPluginReason, true> = {
  CRASHED: true,
  TIMED_OUT: true,
  INVALID_OUTPUT: true,
};
const kPluginInsertStates: Record<PluginInsertState, true> = {
  LOADING: true,
  READY: true,
  FAILED: true,
};
const kPluginInsertFailures: Record<PluginInsertFailure, true> = {
  NOT_FOUND: true,
  INSTANTIATE_FAILED: true,
  UNSUPPORTED_LAYOUT: true,
  PROCESSING_FAILED: true,
  HOST_LOST: true,
  NOT_RESPONDING: true,
};

const kRecordingFormats: Record<RecordingFormat, true> = { WAV: true, FLAC: true };
const kRecorderStates: Record<RecorderState, true> = { STOPPED: true, RECORDING: true };
const kRecorderResults: Record<RecorderResult, true> = {
  OK: true,
  DISK_FULL: true,
  IO_ERROR: true,
  FOLDER_UNAVAILABLE: true,
};
const kMediaTransports: Record<MediaTransport, true> = {
  STOPPED: true,
  PLAYING: true,
  PAUSED: true,
};
const kMediaResults: Record<MediaResult, true> = {
  OK: true,
  NOT_FOUND: true,
  UNSUPPORTED_FORMAT: true,
  IO_ERROR: true,
};

const kVideoSourceKinds: Record<VideoSourceKind, true> = {
  STILL_IMAGE: true,
  WINDOW: true,
  DISPLAY: true,
};
const kVideoSourceStatuses: Record<VideoSourceStatus, true> = {
  PENDING: true,
  ACTIVE: true,
  LOST: true,
  UNSUPPORTED: true,
};
const kVideoProcessStates: Record<VideoProcessState, true> = {
  STOPPED: true,
  STARTING: true,
  RUNNING: true,
  FAILED: true,
};
const kVideoRecorderStates: Record<VideoRecorderState, true> = { STOPPED: true, RECORDING: true };
const kVideoOutputStates: Record<VideoOutputState, true> = {
  STOPPED: true,
  CONNECTING: true,
  RUNNING: true,
  TESTING: true,
};
const kVideoOutputKeyLengths: Record<VideoOutputKeyLength, true> = { AES_128: true, AES_256: true };
const kVideoOutputResults: Record<VideoOutputResult, true> = {
  OK: true,
  RESOLVE_FAILED: true,
  CONNECT_FAILED: true,
  REJECTED: true,
  CONNECTION_LOST: true,
  ENCODER_UNAVAILABLE: true,
  ENCODE_FAILED: true,
  DEVICE_LOST: true,
  PROCESS_FAILED: true,
};
const kVideoRecorderResults: Record<VideoRecorderResult, true> = {
  OK: true,
  DISK_FULL: true,
  WRITE_FAILED: true,
  WRITE_STALLED: true,
  ENCODER_UNAVAILABLE: true,
  ENCODE_FAILED: true,
  DEVICE_LOST: true,
  FOLDER_UNAVAILABLE: true,
  PROCESS_FAILED: true,
};
const kUpdateStates: Record<UpdateState, true> = { IDLE: true, CHECKING: true, APPLYING: true };
const kUpdateCheckResults: Record<UpdateCheckResult, true> = {
  UP_TO_DATE: true,
  AVAILABLE: true,
  REJECTED: true,
  FAILED: true,
};

const kDiagnosticsStates: Record<DiagnosticsState, true> = { IDLE: true, CREATING: true };

/** JSON の例に現れた状態の値を集める。 */
class Seen {
  private readonly values = new Map<object, Set<string>>();

  add(table: object, value: string | null): void {
    if (value === null) return;
    expect(Object.keys(table)).toContain(value);
    const set = this.values.get(table) ?? new Set<string>();
    set.add(value);
    this.values.set(table, set);
  }

  /** 一覧の値がすべて現れたか。 */
  coversAll(table: object): boolean {
    return (this.values.get(table)?.size ?? 0) === Object.keys(table).length;
  }
}

function expectKeys(value: object, keys: string[]): void {
  expect(Object.keys(value).sort()).toEqual(keys);
}

function checkSession(session: SessionInfo, seen: Seen): void {
  expectKeys(session, kSessionKeys);
  seen.add(kSessionStates, session.state);
  seen.add(kErrorCodes, session.error_code);
  seen.add(kOutputDeviceStates, session.output_device_state);
  for (const device of session.midi_devices) expectKeys(device, kMidiDeviceKeys);
}

function checkChannel(channel: ChannelStrip, seen: Seen): void {
  expectKeys(channel, kChannelKeys);
  seen.add(kConnectionStates, channel.connection_state);
  seen.add(kSignalStates, channel.signal_state);
  seen.add(kErrorCodes, channel.error_code);
  seen.add(kInputSourceKinds, channel.source_kind);
}

function checkMaster(master: MasterStrip, seen: Seen): void {
  expectKeys(master, kMasterKeys);
  seen.add(kMasterMuteReasons, master.master_mute_reason);
}

function checkPending(pending: PendingParticipant[]): void {
  for (const participant of pending) expectKeys(participant, kPendingKeys);
}

function checkRoutingConfig(config: RoutingConfig, seen: Seen): void {
  expectKeys(config, kRoutingConfigKeys);
  for (const bus of config.buses) {
    expectKeys(bus, kRoutingBusKeys);
    seen.add(kBusKinds, bus.kind);
  }
  for (const output of config.outputs) expectKeys(output, kRoutingOutputKeys);
  for (const send of config.sends) {
    expectKeys(send, kRoutingSendKeys);
    seen.add(kSendTaps, send.tap);
  }
  for (const delay of config.delays) expectKeys(delay, kRoutingDelayKeys);
  for (const delay of config.input_delays) expectKeys(delay, kInputDelayKeys);
  for (const instrument of config.instruments) expectKeys(instrument, kRoutingInstrumentKeys);
  for (const route of config.midi_routes) {
    expectKeys(route, kRoutingMidiRouteKeys);
    seen.add(kMidiSourceKinds, route.source_kind);
  }
}

function checkRouteLevel(level: RouteLevel): void {
  expectKeys(level, kRouteLevelKeys);
}

function checkRouting(routing: RoutingInfo, seen: Seen): void {
  expectKeys(routing, kRoutingKeys);
  checkRoutingConfig(routing.applied, seen);
  if (routing.staged !== null) {
    expectKeys(routing.staged, kStagedKeys);
    checkRoutingConfig(routing.staged.config, seen);
    expectKeys(routing.staged.check, kCheckKeys);
    seen.add(kRoutingIssues, routing.staged.check.issue);
  }
  for (const level of routing.levels) checkRouteLevel(level);
}

function checkExternalOutputConfig(config: ExternalOutputConfig, seen: Seen): void {
  expectKeys(config, kExternalOutputConfigKeys);
  seen.add(kExternalOutputProfiles, config.profile);
  seen.add(kSrtpSuites, config.crypto_suite);
}

function checkExternalOutput(output: ExternalOutput, seen: Seen): void {
  expectKeys(output, kExternalOutputKeys);
  checkExternalOutputConfig(output.config, seen);
  seen.add(kExternalOutputStates, output.state);
  seen.add(kExternalOutputResults, output.last_result);
}

function checkPlugins(plugins: PluginsInfo, seen: Seen): void {
  expectKeys(plugins, kPluginsKeys);
  for (const file of plugins.blocked) {
    expectKeys(file, kBlockedPluginFileKeys);
    seen.add(kBlockedPluginReasons, file.reason);
  }
  for (const insert of plugins.inserts) {
    expectKeys(insert, kPluginInsertStatusKeys);
    seen.add(kPluginInsertStates, insert.state);
    seen.add(kPluginInsertFailures, insert.failure);
  }
}

function checkRecorder(recorder: Recorder, seen: Seen): void {
  expectKeys(recorder, kRecorderKeys);
  expectKeys(recorder.config, kRecorderConfigKeys);
  seen.add(kRecordingFormats, recorder.config.format);
  seen.add(kRecorderStates, recorder.state);
  seen.add(kRecorderResults, recorder.last_result);
  for (const track of recorder.tracks) expectKeys(track, kRecordingTrackKeys);
}

function checkMediaPlayer(player: MediaPlayer, seen: Seen): void {
  expectKeys(player, kMediaPlayerKeys);
  seen.add(kMediaTransports, player.transport);
  seen.add(kMediaResults, player.last_result);
}

function checkMediaLibrary(files: MediaFile[]): void {
  for (const file of files) expectKeys(file, kMediaFileKeys);
}

function checkVideoSourceConfig(config: VideoSourceConfig, seen: Seen): void {
  expectKeys(config, kVideoSourceConfigKeys);
  seen.add(kVideoSourceKinds, config.kind);
}

function checkVideoSceneConfig(config: VideoSceneConfig): void {
  expectKeys(config, kVideoSceneConfigKeys);
  for (const layer of config.layers) {
    expectKeys(layer, kVideoLayerKeys);
    expectKeys(layer.geometry, kVideoLayerGeometryKeys);
  }
}

function checkUiMessage(message: UiToEngineMessage, seen: Seen): void {
  switch (message.type) {
    case "add_video_source":
    case "set_video_source":
      checkVideoSourceConfig(message.config, seen);
      return;
    case "add_video_scene":
    case "set_video_scene":
      checkVideoSceneConfig(message.config);
      return;
    case "set_video_canvas":
      expectKeys(message.canvas, kVideoCanvasKeys);
      return;
    case "set_video_layer_geometry":
      expectKeys(message.geometry, kVideoLayerGeometryKeys);
      return;
    case "set_video_output_config":
      expectKeys(message.config, kVideoOutputConfigKeys);
      return;
    default:
      return;
  }
}

function checkClient(client: ClientSnapshot, seen: Seen): void {
  expectKeys(client, kClientKeys);
  for (const device of client.input_devices) expectKeys(device, kInputDeviceKeys);
  for (const device of client.output_devices) expectKeys(device, kOutputDeviceKeys);
  seen.add(kClientStates, client.client_state);
  seen.add(kErrorCodes, client.failure_code);
}

function checkEngineMessage(message: EngineToUiMessage, seen: Seen): void {
  expectKeys(message, kEngineMessageKeys[message.type]);
  switch (message.type) {
    case "mixer_snapshot":
      expectKeys(message.snapshot, kMixerSnapshotKeys);
      checkSession(message.snapshot.session, seen);
      for (const channel of message.snapshot.channels) checkChannel(channel, seen);
      checkMaster(message.snapshot.master, seen);
      checkPending(message.snapshot.pending);
      checkRouting(message.snapshot.routing, seen);
      checkExternalOutput(message.snapshot.external_output, seen);
      checkRecorder(message.snapshot.recorder, seen);
      checkMediaPlayer(message.snapshot.media_player, seen);
      checkMediaLibrary(message.snapshot.media_library);
      return;
    case "client_snapshot":
      checkClient(message.snapshot, seen);
      return;
    case "session_updated":
      checkSession(message.session, seen);
      return;
    case "channel_updated":
      checkChannel(message.channel, seen);
      return;
    case "master_updated":
      checkMaster(message.master, seen);
      return;
    case "pending_updated":
      checkPending(message.pending);
      return;
    case "client_updated":
      checkClient(message.client, seen);
      return;
    case "routing_updated":
      checkRouting(message.routing, seen);
      return;
    case "route_level_updated":
      checkRouteLevel(message.level);
      return;
    case "external_output_updated":
      checkExternalOutput(message.external_output, seen);
      return;
    case "plugins_updated":
      checkPlugins(message.plugins, seen);
      return;
    case "recorder_updated":
      checkRecorder(message.recorder, seen);
      return;
    case "media_player_updated":
      checkMediaPlayer(message.media_player, seen);
      return;
    case "media_library_updated":
      checkMediaLibrary(message.files);
      return;
    case "update_updated":
      expectKeys(message.update, kUpdateKeys);
      seen.add(kUpdateStates, message.update.state);
      seen.add(kUpdateCheckResults, message.update.last_check);
      return;
    case "diagnostics_updated":
      expectKeys(message.diagnostics, kDiagnosticsKeys);
      seen.add(kDiagnosticsStates, message.diagnostics.state);
      return;
    case "plugin_catalog_page":
      for (const entry of message.plugins) expectKeys(entry, kPluginEntryKeys);
      return;
    case "reject":
      seen.add(kErrorCodes, message.error_code);
      return;
    case "link_stats":
      for (const stat of Object.values(message.stats)) expectKeys(stat, kLinkStatKeys);
      return;
    case "video_updated":
      expectKeys(message.video, kVideoInfoKeys);
      expectKeys(message.video.canvas, kVideoCanvasKeys);
      return;
    case "video_source_updated":
      expectKeys(message.source, kVideoSourceKeys);
      checkVideoSourceConfig(message.source.config, seen);
      seen.add(kVideoSourceStatuses, message.source.status);
      return;
    case "video_scene_updated":
      expectKeys(message.scene, kVideoSceneKeys);
      checkVideoSceneConfig(message.scene.config);
      return;
    case "video_process_updated":
      seen.add(kVideoProcessStates, message.state);
      return;
    case "video_recorder_updated":
      expectKeys(message.recorder, kVideoRecorderKeys);
      seen.add(kVideoRecorderStates, message.recorder.state);
      seen.add(kVideoRecorderResults, message.recorder.last_result);
      return;
    case "video_output_updated":
      expectKeys(message.output, kVideoOutputKeys);
      expectKeys(message.output.config, kVideoOutputConfigKeys);
      seen.add(kVideoOutputKeyLengths, message.output.config.key_length);
      seen.add(kVideoOutputStates, message.output.state);
      seen.add(kVideoOutputResults, message.output.last_result);
      return;
    case "channel_removed":
    case "video_source_removed":
    case "video_scene_removed":
    case "video_layer_geometry_ack":
    case "ack":
    case "gain_ack":
    case "meters":
    case "notice":
    case "invite_received":
    case "video_preview":
    case "engine_lost":
      return;
  }
}

// JSON の例は型の検査を通らない（文字列が string に広がる）ので、実行時に確かめる前提で型を付け直す。
const kUiExamples = uiToEngineExamples as unknown as UiToEngineMessage[];
const kEngineExamples = engineToUiExamples as unknown as EngineToUiMessage[];

describe("messages", () => {
  it("UI からエンジンへの例が、すべての種別を型と同じフィールドで含む", () => {
    const types = new Set<string>();
    const seen = new Seen();
    for (const message of kUiExamples) {
      expect(Object.keys(kUiMessageKeys)).toContain(message.type);
      expectKeys(message, kUiMessageKeys[message.type]);
      checkUiMessage(message, seen);
      types.add(message.type);
    }
    expect([...types].sort()).toEqual(Object.keys(kUiMessageKeys).sort());
    expect(seen.coversAll(kVideoSourceKinds)).toBe(true);
  });

  it("エンジンから UI への例が、すべての種別と正規名を型と同じフィールドで含む", () => {
    const types = new Set<string>();
    const seen = new Seen();
    for (const message of kEngineExamples) {
      expect(Object.keys(kEngineMessageKeys)).toContain(message.type);
      checkEngineMessage(message, seen);
      types.add(message.type);
    }
    expect([...types].sort()).toEqual(Object.keys(kEngineMessageKeys).sort());
    for (const table of [
      kSessionStates,
      kConnectionStates,
      kSignalStates,
      kOutputDeviceStates,
      kMasterMuteReasons,
      kClientStates,
      kErrorCodes,
      kBusKinds,
      kSendTaps,
      kRoutingIssues,
      kMidiSourceKinds,
      kInputSourceKinds,
      kExternalOutputStates,
      kExternalOutputProfiles,
      kSrtpSuites,
      kExternalOutputResults,
      kBlockedPluginReasons,
      kPluginInsertStates,
      kPluginInsertFailures,
      kRecordingFormats,
      kRecorderStates,
      kRecorderResults,
      kMediaTransports,
      kMediaResults,
      kVideoSourceKinds,
      kVideoSourceStatuses,
      kVideoProcessStates,
      kVideoRecorderStates,
      kVideoRecorderResults,
      kVideoOutputStates,
      kVideoOutputKeyLengths,
      kVideoOutputResults,
      kUpdateStates,
      kUpdateCheckResults,
      kDiagnosticsStates,
    ]) {
      expect(seen.coversAll(table)).toBe(true);
    }
  });

  it("エンジンから UI への例をストアにそのまま取り込める", () => {
    const mixer = new MixerStore();
    const client = new ClientStore();
    for (const message of kEngineExamples) {
      mixer.apply(message);
      client.apply(message);
    }
    // 例の最後の mixer_snapshot（IDLE）のあとに、差分イベントで ch1 が足される。
    expect(mixer.get()?.channels.map((c) => c.entity_id)).toEqual(["ch1"]);
    expect(mixer.get()?.pending).toEqual([]);
    // 子機の状態は最後の client_updated（FAILED、REJECTED）になる。
    expect(client.get()?.client_state).toBe("FAILED");
    expect(client.get()?.failure_code).toBe("REJECTED");
  });
});
