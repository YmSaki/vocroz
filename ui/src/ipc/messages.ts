// SPDX-License-Identifier: AGPL-3.0-only
// UI とエンジンの間でやり取りするメッセージの型。
//
// スキーマの正本は modules/control-protocol（C++）で、このファイルはその対になる定義（AGENTS.md 第 4.4 節）。
// 両者の食い違いは、modules/control-protocol/tests/data/ の全メッセージの JSON の例を C++ と UI の両方の
// テストで読んで見つける（docs/adr/0015-control-protocol-messages.md）。メッセージを変えるときは、
// C++ の型、JSON の例、このファイルを同じ PR で変更する。
//
// revision は、コマンドで変更できる値（ミュート、入力の選択など）が変わったときだけ進む。
// 接続状態や信号状態のように、エンジンが観測して変わるだけの値の変化では進まない。
//
// 状態の値は仕様書の正規名（UPPER_SNAKE_CASE）、フラグは lower_snake_case で受け取る。
// UI は正規名を画面に出さず、i18n の表示ラベルに変換して表示する。

import type { GainDb } from "../utils/db";

export type { GainDb };

/** 親機のセッション状態。 */
export type SessionState = "IDLE" | "CREATING" | "READY" | "ACTIVE" | "ENDING" | "ERROR";

/** 親機側から見た参加者の接続状態。PENDING の参加者はストリップを持たず、承認パネルにだけ出る。 */
export type ConnectionState =
  "PENDING" | "CONNECTING" | "CONNECTED" | "RECONNECTING" | "LOST" | "FAILED";

/** 信号状態。接続状態が CONNECTED のときだけ値を持つ。 */
export type SignalState = "RECEIVING" | "PAUSED" | "RESUMING" | "NO_SIGNAL";

/** 親機の出力デバイスの状態。 */
export type OutputDeviceState = "NONE" | "OPEN" | "LOST";

/** Master をミュートした主体。SAFETY はエンジンが安全のために設定したもの。 */
export type MasterMuteReason = "OPERATOR" | "SAFETY";

/** 子機の接続状態。 */
export type ClientState =
  | "DISCONNECTED"
  | "RESOLVING"
  | "AUTHENTICATING"
  | "WAITING_APPROVAL"
  | "CONNECTING"
  | "CONNECTED"
  | "RECONNECTING"
  | "FAILED";

/**
 * エンジンが返すエラーコード。UI はこのコードからローカライズ済みのメッセージを表示する。
 * 子機の FAILED と DISCONNECTED の理由、セッションとストリップの失敗の原因、コマンドの拒否理由に共通で使う。
 */
export type ErrorCode =
  | "REJECTED"
  | "INVITE_EXPIRED"
  | "INVITE_REVOKED"
  | "INVITE_INVALID"
  | "UNREACHABLE"
  | "RECONNECT_TIMEOUT"
  | "SESSION_ENDED"
  | "REVISION_CONFLICT"
  | "NOT_FOUND"
  | "INVALID_STATE"
  | "ENGINE_ERROR"
  | "DEVICE_UNAVAILABLE"
  | "INVITE_UNVERIFIABLE"
  | "HOST_KEY_MISMATCH";

/** ルーティングのバスの種類。処理は同じで、表示と既定の送り方だけが違う。 */
export type BusKind = "USER" | "CUE";

/** センドを取り出す位置。PRE_FADER は送り元のフェーダーとミュートの前で、センドのミュートでだけ止まる。 */
export type SendTap = "POST_FADER" | "PRE_FADER";

/** 子機の入力の種類。MICROPHONE は入力デバイス、APP_AUDIO は PC 内のアプリ音声。 */
export type InputSourceKind = "MICROPHONE" | "APP_AUDIO";

/** ステージングしたルーティングを適用できない理由。 */
export type RoutingIssue =
  | "INVALID_ID"
  | "DUPLICATE_ID"
  | "TOO_MANY_ITEMS"
  | "UNKNOWN_NODE"
  | "INVALID_SEND"
  | "INVALID_SEND_TAP"
  | "DELAY_OUT_OF_RANGE"
  | "OUTPUT_CHANNEL_OUT_OF_RANGE"
  | "OVERLAPPING_OUTPUTS"
  | "UNDELAYED_LOOP"
  | "UNKNOWN_PLUGIN"
  | "UNSUPPORTED_PLUGIN"
  | "INVALID_MIDI_ROUTE";

/** MIDI の経路の送り元の種類。DEVICE は親機につないだ MIDI デバイス、STRIP は子機の MIDI。 */
export type MidiSourceKind = "DEVICE" | "STRIP";

/** SRTP 外部出力の状態。起動時は STOPPED（docs/adr/0040-srtp-external-output.md）。 */
export type ExternalOutputState = "STOPPED" | "RUNNING" | "TESTING";

/** 外部出力のコーデックのプロファイル。どちらも Opus の 5 ms フレーム。 */
export type ExternalOutputProfile = "OPUS_STEREO" | "OPUS_MONO";

/** SRTP の暗号スイート。SDES の a=crypto の名前に合わせる。 */
export type SrtpSuite = "AES_CM_128_HMAC_SHA1_80" | "AES_CM_128_HMAC_SHA1_32";

/** 外部出力の開始か接続テストの結果。 */
export type ExternalOutputResult = "OK" | "RESOLVE_FAILED" | "SEND_FAILED";

/** スキャンで読み込み不可にしたプラグインファイルの理由。 */
export type BlockedPluginReason = "CRASHED" | "TIMED_OUT" | "INVALID_OUTPUT";

/** 挿入のプラグインの読み込みの状態（docs/adr/0042-plugin-insert.md）。 */
export type PluginInsertState = "LOADING" | "READY" | "FAILED";

/** 挿入のプラグインが失敗した理由。 */
export type PluginInsertFailure =
  | "NOT_FOUND"
  | "INSTANTIATE_FAILED"
  | "UNSUPPORTED_LAYOUT"
  | "PROCESSING_FAILED"
  /** アウトオブプロセスのホストが終わった（プラグインが落ちた）。docs/adr/0063-plugin-out-of-process.md */
  | "HOST_LOST"
  /** アウトオブプロセスのホストが応答しない（プラグインが止まった）。 */
  | "NOT_RESPONDING";

/** 録音のファイルの形式。どちらも 48 kHz、24 bit（docs/adr/0043-recording-and-media-player.md）。 */
export type RecordingFormat = "WAV" | "FLAC";

/** 録音の状態。起動時は必ず STOPPED。 */
export type RecorderState = "STOPPED" | "RECORDING";

/** 録音の開始か、録音中の書き出しの結果。 */
export type RecorderResult = "OK" | "DISK_FULL" | "IO_ERROR" | "FOLDER_UNAVAILABLE";

/**
 * 映像のプロセス（pa-video）の状態（docs/adr/0046-video-architecture.md）。起動時は STOPPED。
 * FAILED は自動の再起動の上限を超えて止めた状態で、オペレーターの操作でだけ起動し直す。
 */
export type VideoProcessState = "STOPPED" | "STARTING" | "RUNNING" | "FAILED";

/** 番組の映像の録画の状態（docs/adr/0046-video-architecture.md）。起動時は STOPPED。 */
export type VideoRecorderState = "STOPPED" | "RECORDING";

/**
 * 番組の映像の録画の開始か、録画の結果。OK 以外はどれも録画だけを止めた理由で、音声は止めない。
 * 失敗したときは notice（code は video_recording_*）も届く。
 */
export type VideoRecorderResult =
  | "OK"
  | "DISK_FULL"
  | "WRITE_FAILED"
  | "WRITE_STALLED"
  | "ENCODER_UNAVAILABLE"
  | "ENCODE_FAILED"
  | "DEVICE_LOST"
  | "FOLDER_UNAVAILABLE"
  | "PROCESS_FAILED";

/**
 * 映像の外部出力（SRT 上の MPEG-TS）の状態（docs/adr/0046-video-architecture.md）。起動時と映像のプロセスの
 * 再起動の後は STOPPED。
 */
export type VideoOutputState = "STOPPED" | "CONNECTING" | "RUNNING" | "TESTING";

/** 映像の外部出力の SRT の AES の鍵長。受信側の設定と合わせる。 */
export type VideoOutputKeyLength = "AES_128" | "AES_256";

/**
 * 映像の外部出力の開始、送信中、接続テストの結果。OK 以外はどれも外部出力だけを止めた理由で、音声と録画は
 * 止めない。失敗と接続テストの結果は notice（code は video_output_*）も届く。
 */
export type VideoOutputResult =
  | "OK"
  | "RESOLVE_FAILED"
  | "CONNECT_FAILED"
  | "REJECTED"
  | "CONNECTION_LOST"
  | "ENCODER_UNAVAILABLE"
  | "ENCODE_FAILED"
  | "DEVICE_LOST"
  | "PROCESS_FAILED";

/** メディアプレイヤーの再生の状態。起動時とファイルを読み込んだ直後は STOPPED。 */
export type MediaTransport = "STOPPED" | "PLAYING" | "PAUSED";

/** メディアプレイヤーのファイルの読み込みの結果。 */
export type MediaResult = "OK" | "NOT_FOUND" | "UNSUPPORTED_FORMAT" | "IO_ERROR";

/** 映像のソースの種類（docs/adr/0046-video-architecture.md）。 */
export type VideoSourceKind = "STILL_IMAGE" | "WINDOW" | "DISPLAY";

/**
 * 映像のソースの状態。エンジンが観測して変わる値で、revision は進まない。
 * LOST はウィンドウやディスプレイを見失った状態で、別のものへ暗黙に切り替えない。
 * ソースを設定し直すか、映像のプロセスを起動し直すまで LOST のまま。
 */
export type VideoSourceStatus = "PENDING" | "ACTIVE" | "LOST" | "UNSUPPORTED";

/** 更新の確認と適用の状態。APPLYING の後、remote-pa は終了して pa-updater が起動し直す。 */
export type UpdateState = "IDLE" | "CHECKING" | "APPLYING";

/** 直前の更新の確認の結果。 */
export type UpdateCheckResult = "UP_TO_DATE" | "AVAILABLE" | "REJECTED" | "FAILED";

/** 診断レポートの作成の状態（docs/adr/0061-diagnostic-report-from-ui.md）。 */
export type DiagnosticsState = "IDLE" | "CREATING";

// ---------------------------------------------------------------------------
// 親機モードと子機モードに共通の状態
// ---------------------------------------------------------------------------

/**
 * 更新の確認と適用の状態。entity_id は "update"。
 * pa-engine ではなく remote-pa が持ち、親機モードと子機モードの両方で update_updated で届く
 * （docs/adr/0013-installer-and-updater.md）。スナップショットには含まれない。
 */
export interface UpdateInfo {
  entity_id: string;
  revision: number;
  state: UpdateState;
  /** 適用できる新しい版のバージョン。なければ null。 */
  available_version: string | null;
  /** 直前の確認の結果。まだ確認していなければ null。 */
  last_check: UpdateCheckResult | null;
}

/**
 * 診断レポートの作成の状態。entity_id は "diagnostics"。
 * pa-engine ではなく remote-pa が持ち、親機モードと子機モードの両方で diagnostics_updated で届く
 * （docs/adr/0061-diagnostic-report-from-ui.md）。スナップショットには含まれない。
 * 作り終えたら notice（diagnostic_report_created か diagnostic_report_failed）も届く。
 */
export interface DiagnosticsInfo {
  entity_id: string;
  revision: number;
  state: DiagnosticsState;
}

// ---------------------------------------------------------------------------
// 親機モードの状態
// ---------------------------------------------------------------------------

/** 親機で選べる出力デバイス。 */
export interface OutputDevice {
  /** デバイス固有の永続 ID（エンドポイント ID）。 */
  id: string;
  name: string;
}

/** MIDI 入力ポート。親機では MIDI の経路のソースに、子機では親機へ送る MIDI の入力に選ぶ。 */
export interface MidiDevice {
  /** ポートの永続 ID。抜き差しや再起動をまたいで同じポートを指す。 */
  id: string;
  name: string;
}

/** 親機のセッション全体の状態。ステータス帯に表示する。 */
export interface SessionInfo {
  entity_id: string;
  revision: number;
  name: string;
  state: SessionState;
  /** ERROR のときの原因コード。 */
  error_code: ErrorCode | null;
  /** 招待 URL。READY と ACTIVE のときだけ値を持つ。 */
  invite_url: string | null;
  output_device_state: OutputDeviceState;
  /** OPEN のときのデバイス名。 */
  output_device_name: string | null;
  /** 選択中の出力デバイスの ID。NONE では null。LOST では抜けたデバイスの ID を残す。 */
  output_device_id: string | null;
  /** 選べる出力デバイス。UI の接続時と、選択や抜去のときにエンジンが列挙し直す。 */
  output_devices: OutputDevice[];
  /** 全チャンネル共通の目標レイテンシー（ジッターバッファの上限、ms）。 */
  latency_target_ms: number;
  /** 親機につながっている MIDI 入力ポート。MIDI の経路の送り元として選ぶ。 */
  midi_devices: MidiDevice[];
}

/** 入力チャンネルストリップ 1 本の状態。並び順はエンジンが決め、UI は並べ替えない。 */
export interface ChannelStrip {
  entity_id: string;
  revision: number;
  participant_id: string;
  name: string;
  /** 参加者を見分けるための短い識別 ID。 */
  short_id: string;
  connection_state: Exclude<ConnectionState, "PENDING">;
  /** connection_state が CONNECTED のときだけ値を持つ。 */
  signal_state: SignalState | null;
  /** 子機側の送信ミュート。親機からは解除できない。 */
  send_muted: boolean;
  /** 親機側のチャンネルミュート。 */
  channel_muted: boolean;
  gain_db: GainDb;
  /** FAILED のときの原因コード。 */
  error_code: ErrorCode | null;
  /** 子機の入力の種類。1 台の子機の入力ごとに 1 本のストリップになる。 */
  source_kind: InputSourceKind;
  /** 入力のチャンネル数（1 か 2）。 */
  channel_count: number;
  /** 同じ子機の同じ種類の入力の中での番号（1 から）。 */
  source_number: number;
  /** 親機から子機への返送モニター（Minus-Me）のミュート。ミュート中は返送を送らない。初期値は true。 */
  return_muted: boolean;
}

/** Master ストリップの状態。 */
export interface MasterStrip {
  entity_id: string;
  revision: number;
  gain_db: GainDb;
  master_muted: boolean;
  /** master_muted が true のときの理由。 */
  master_mute_reason: MasterMuteReason | null;
}

/** 承認待ちの参加者。 */
export interface PendingParticipant {
  entity_id: string;
  revision: number;
  name: string;
  short_id: string;
}

/** ルーティングのバス。entity_id は "bus-" で始める。 */
export interface RoutingBus {
  entity_id: string;
  name: string;
  kind: BusKind;
}

/** 追加の物理出力。メインの出力と同じデバイスの、device_channel から 2 チャンネルに書く。entity_id は "out-" で始める。 */
export interface RoutingOutput {
  entity_id: string;
  name: string;
  device_channel: number;
}

/**
 * センド（ノードからノードへの結線）。entity_id は "send-" で始める。
 * ストリップから Master と、Master からメインの出力への結線は暗黙にあるので書かない。
 */
export interface RoutingSend {
  entity_id: string;
  from: string;
  to: string;
  tap: SendTap;
}

/** フィードバック経路の遅延ノード。entity_id は "delay-" で始める。 */
export interface RoutingDelay {
  entity_id: string;
  delay_ms: number;
}

/** 入力ストリップの手動ディレイ。 */
export interface InputDelay {
  strip_id: string;
  delay_ms: number;
}

/**
 * プラグインの挿入。entity_id は "fx-" で始める。同じ挿す先の挿入は、一覧の順に直列につなぐ。
 * target はストリップ、"master"、バスの entity_id、plugin_id はプラグインの一覧の識別子。
 */
export interface RoutingInsert {
  entity_id: string;
  target: string;
  plugin_id: string;
}

/**
 * 音源（VSTi）。entity_id は "inst-" で始める。VSTi の音を、フェーダーとミュートを持つ段を通して
 * target（"master" かバスの entity_id）へ流す。新しい音源はミュートで作られる
 * （docs/adr/0056-instrument-and-midi-routing.md）。
 */
export interface RoutingInstrument {
  entity_id: string;
  /** 表示名。空ならプラグインの名前で示す。 */
  name: string;
  /** VSTi の識別子（プラグインの一覧の plugin_id）。 */
  plugin_id: string;
  target: string;
}

/**
 * MIDI の経路。entity_id は "midi-" で始める。source_id は DEVICE なら MIDI 入力ポートの永続 ID、
 * STRIP ならストリップの entity_id。instrument は送り先の音源の entity_id。
 */
export interface RoutingMidiRoute {
  entity_id: string;
  source_kind: MidiSourceKind;
  source_id: string;
  instrument: string;
}

/** ルーティングの構成。UI がステージングし、エンジンが検証して適用する。 */
export interface RoutingConfig {
  buses: RoutingBus[];
  outputs: RoutingOutput[];
  sends: RoutingSend[];
  delays: RoutingDelay[];
  input_delays: InputDelay[];
  inserts: RoutingInsert[];
  instruments: RoutingInstrument[];
  midi_routes: RoutingMidiRoute[];
}

/** ステージングした構成の検証の結果。 */
export interface RoutingCheck {
  /** 適用できない理由。null なら適用できる（needs_approval なら承認が要る）。 */
  issue: RoutingIssue | null;
  issue_entity_id: string | null;
  /** ループに含まれるノード。ルーティング画面で強調する。 */
  looped_entity_ids: string[];
  /** 遅延ノードを通るループがあり、適用にはオペレーターの承認が要る。 */
  needs_approval: boolean;
}

/** ステージング中の構成と検証の結果。 */
export interface StagedRouting {
  config: RoutingConfig;
  check: RoutingCheck;
}

/** バス、音源、センドのフェーダーとミュート。新しいバス、音源、センドはミュートで作られる。 */
export interface RouteLevel {
  entity_id: string;
  revision: number;
  gain_db: GainDb;
  muted: boolean;
}

/** ルーティング全体の状態。entity_id は "routing"。 */
export interface RoutingInfo {
  entity_id: string;
  revision: number;
  applied: RoutingConfig;
  /** 適用中の構成のループを、オペレーターが承認して適用した。 */
  feedback_approved: boolean;
  staged: StagedRouting | null;
  levels: RouteLevel[];
}

/** 外部出力の設定。鍵は秘密情報なので含めない。 */
export interface ExternalOutputConfig {
  /** 宛先のホスト名か IP アドレス。未設定は空文字列。 */
  host: string;
  port: number;
  /** 送り出すバスの entity_id か "master"。 */
  source_id: string;
  profile: ExternalOutputProfile;
  /** RTP のペイロードタイプ（96〜127）。 */
  payload_type: number;
  crypto_suite: SrtpSuite;
}

/** SRTP 外部出力の状態。entity_id は "external_output"。 */
export interface ExternalOutput {
  entity_id: string;
  revision: number;
  config: ExternalOutputConfig;
  /** 鍵を設定済みか。鍵そのものはエンジンから UI へ送らない。 */
  key_configured: boolean;
  state: ExternalOutputState;
  /** 直前の開始か接続テストの結果。まだなければ null。 */
  last_result: ExternalOutputResult | null;
}

/** 挿入に使えるプラグイン 1 つ（プラグインの一覧の 1 項目）。 */
export interface PluginEntry {
  /** 挿入の plugin_id に使う識別子。 */
  plugin_id: string;
  name: string;
  vendor: string;
  version: string;
  /** 音声入力を持たない VSTi。挿入にはできない。 */
  is_instrument: boolean;
}

/** スキャンで読み込み不可にしたプラグインファイル。 */
export interface BlockedPluginFile {
  /** ファイルのパス。長すぎればファイル名だけ。 */
  path: string;
  reason: BlockedPluginReason;
}

/** 挿入 1 つの読み込みの状態。 */
export interface PluginInsertStatus {
  entity_id: string;
  state: PluginInsertState;
  /** FAILED のときの理由。それ以外は null。 */
  failure: PluginInsertFailure | null;
  /** 挿入のプラグインが信頼済み（インプロセスで動かす）なら true。false ならアウトオブプロセス。 */
  trusted: boolean;
}

/**
 * プラグインのスキャンと挿入の状態。entity_id は "plugins"。
 * スナップショットとは別のメッセージ（plugins_updated）で届く。プラグインの一覧は、同じ
 * catalog_generation のページ（plugin_catalog_page）を catalog_size 件そろえて作る。
 */
export interface PluginsInfo {
  entity_id: string;
  revision: number;
  scanning: boolean;
  catalog_generation: number;
  catalog_size: number;
  blocked: BlockedPluginFile[];
  inserts: PluginInsertStatus[];
}

/** 録音の設定。 */
export interface RecorderConfig {
  format: RecordingFormat;
  /** メディアフォルダ（録音の保存先で、プレイヤーのライブラリの場所）。エンジンが既定値を入れる。 */
  folder: string;
  /** 録る対象（ストリップ、"master"、バスの entity_id）。この順に番号を振ってファイルにする。 */
  sources: string[];
}

/** 録音中か直前の録音のトラック 1 本。 */
export interface RecordingTrackInfo {
  source_id: string;
  /** ファイル名（テイクのフォルダの中）。 */
  file_name: string;
  /** ディスクの書き込みが間に合わず、無音で埋めた長さ（ms）。 */
  dropped_ms: number;
}

/**
 * 録音の状態。entity_id は "recorder"。
 * revision は設定の変更、録音の開始と停止で進む。経過時間と欠落は観測値なので進まない。
 */
export interface Recorder {
  entity_id: string;
  revision: number;
  config: RecorderConfig;
  state: RecorderState;
  /** 録音中か直前の録音のテイク（メディアフォルダの中のフォルダ名）。 */
  take: string | null;
  /** 録音中か直前の録音の経過時間（ms）。 */
  elapsed_ms: number;
  tracks: RecordingTrackInfo[];
  /** 直前の開始か録音の結果。まだなければ null。 */
  last_result: RecorderResult | null;
}

/**
 * メディアプレイヤーの状態。entity_id は "media_player"。
 * revision はファイルの読み込み、再生の操作、シーク、流す先の変更で進む。再生位置と、ファイルの
 * 終わりでの停止は観測値なので進まない。
 */
export interface MediaPlayer {
  entity_id: string;
  revision: number;
  /** 読み込んだファイルのライブラリの相対パス。なければ null。 */
  file: string | null;
  /** 読み込んだファイルのチャンネル数（1 か 2）。ファイルがなければ 0。 */
  channels: number;
  duration_ms: number;
  /** 流す先（"master" かバスの entity_id）。 */
  target: string;
  transport: MediaTransport;
  position_ms: number;
  /** 直前の読み込みか再生の結果。まだなければ null。 */
  last_result: MediaResult | null;
}

/** メディアのライブラリのファイル 1 つ。 */
export interface MediaFile {
  /** メディアフォルダからの相対パス（区切りは "/"）。 */
  path: string;
}

/** 親機モードの全状態。接続時にエンジンから届く。 */
export interface MixerSnapshot {
  session: SessionInfo;
  channels: ChannelStrip[];
  master: MasterStrip;
  pending: PendingParticipant[];
  routing: RoutingInfo;
  external_output: ExternalOutput;
  recorder: Recorder;
  media_player: MediaPlayer;
  media_library: MediaFile[];
}

// ---------------------------------------------------------------------------
// 映像（docs/adr/0046-video-architecture.md）
// ---------------------------------------------------------------------------

/** 映像の合成の出力の大きさとフレームレート。1920x1080 か 1280x720、30 か 60 fps。 */
export interface VideoCanvas {
  width: number;
  height: number;
  fps: number;
}

/**
 * 映像のソースの設定。種類で使うフィールドが決まり、使わないフィールドは空文字列にする。
 * 捕まえる対象は、実行ファイル名とタイトル、ディスプレイのデバイス名で識別する。
 */
export interface VideoSourceConfig {
  name: string;
  kind: VideoSourceKind;
  /** STILL_IMAGE の画像のパス（メディアフォルダからの相対パス）。 */
  path: string;
  /** WINDOW の実行ファイル名。 */
  window_executable: string;
  /** WINDOW のタイトル。 */
  window_title: string;
  /** DISPLAY のデバイス名。 */
  display_device: string;
  /** WINDOW と DISPLAY でマウスカーソルを描くか。STILL_IMAGE では常に false。 */
  capture_cursor: boolean;
}

/** 映像のソース 1 つ。entity_id は "src-" で始める。 */
export interface VideoSource {
  entity_id: string;
  revision: number;
  config: VideoSourceConfig;
  status: VideoSourceStatus;
}

/**
 * レイヤーの位置、大きさ、切り抜き、不透明度。
 * 位置と大きさはキャンバスに対する比（0〜1 が画面の中）、切り抜きはソースの画の幅と高さに対する比。
 */
export interface VideoLayerGeometry {
  x: number;
  y: number;
  width: number;
  height: number;
  crop_left: number;
  crop_top: number;
  crop_right: number;
  crop_bottom: number;
  /** 0〜1。 */
  opacity: number;
}

/** シーンのレイヤー 1 枚。layer_id は "layer-" で始め、すべてのシーンを通して一意。 */
export interface VideoLayer {
  layer_id: string;
  source_id: string;
  geometry: VideoLayerGeometry;
}

/** シーンの設定。layers は奥から手前の順。 */
export interface VideoSceneConfig {
  name: string;
  layers: VideoLayer[];
}

/** シーン 1 つ。entity_id は "scene-" で始める。 */
export interface VideoScene {
  entity_id: string;
  revision: number;
  config: VideoSceneConfig;
}

/**
 * 番組の映像の録画。entity_id は "video_recorder"。revision は録画の開始と停止で進む。
 * 録画のファイルは録音と同じメディアフォルダのテイクのフォルダに 01-Program.mp4 で作る。
 */
export interface VideoRecorder {
  entity_id: string;
  revision: number;
  state: VideoRecorderState;
  /** 録画中か直前の録画のテイク（メディアフォルダの中のフォルダ名）。まだなければ null。 */
  take: string | null;
  /** 直前の開始か録画の結果。まだなければ null。 */
  last_result: VideoRecorderResult | null;
}

/** 映像の外部出力の設定。passphrase は秘密情報なので含めない（set_video_output_passphrase で別に送る）。 */
export interface VideoOutputConfig {
  /** 受信側のホスト名か IP アドレス。空なら未設定。 */
  host: string;
  /** 受信側の UDP ポート（1〜65535）。 */
  port: number;
  /** SRT の latency（ms、20〜8000）。 */
  latency_ms: number;
  key_length: VideoOutputKeyLength;
  /** SRT の stream ID。空なら送らない。 */
  stream_id: string;
}

/**
 * 映像の外部出力。entity_id は "video_output"。revision は設定、passphrase、開始と停止、接続テストの開始と、
 * 映像のプロセスから届いた状態と結果の変化で進む。
 */
export interface VideoOutput {
  entity_id: string;
  revision: number;
  config: VideoOutputConfig;
  /** passphrase が設定済みなら true。passphrase そのものはエンジンから返らない。 */
  passphrase_configured: boolean;
  state: VideoOutputState;
  /** 直前の開始、送信、接続テストの結果。まだなければ null。 */
  last_result: VideoOutputResult | null;
}

/**
 * 映像の全体の状態。entity_id は "video"。
 * ソースとシーンはスナップショットに含めず、接続時に video_source_updated と video_scene_updated で 1 つずつ届く。
 */
export interface VideoInfo {
  entity_id: string;
  revision: number;
  canvas: VideoCanvas;
  /** 出力中（プログラム）のシーン。null は黒の画面。 */
  program_scene_id: string | null;
  /** ソースの並び順。 */
  source_ids: string[];
  /** シーンの並び順。 */
  scene_ids: string[];
}

// ---------------------------------------------------------------------------
// 子機モードの状態
// ---------------------------------------------------------------------------

/** 子機で選べる入力デバイス。id はデバイス固有の永続 ID。 */
export interface InputDevice {
  id: string;
  name: string;
}

/** 子機モードの全状態。 */
export interface ClientSnapshot {
  entity_id: string;
  revision: number;
  client_state: ClientState;
  /** FAILED の原因、または DISCONNECTED の直前の終了理由。 */
  failure_code: ErrorCode | null;
  /** 接続先のセッション名。わかるまでは null。 */
  session_name: string | null;
  input_devices: InputDevice[];
  /** 選択中の入力デバイス。null は「入力なし」。 */
  selected_input_id: string | null;
  /** 選択中のデバイスが抜去されて入力がない状態。 */
  input_missing: boolean;
  send_muted: boolean;
  /** 送信レベル（-60〜+12 dB）。 */
  send_level_db: number;
  /** 親機が返送モニターをミュート（OFF）にしている。子機からは解除できない。 */
  return_muted: boolean;
  /** マイクのチャンネル数（1: モノラル、2: ステレオ）。 */
  input_channels: 1 | 2;
  /** アプリ音声（再生デバイスのループバック）を送るか。 */
  app_audio: boolean;
  /** 返送を鳴らせる出力デバイス。 */
  output_devices: OutputDevice[];
  /** 返送を鳴らす出力デバイス。null は「出力なし」。抜去されたときも ID を残す。 */
  selected_output_id: string | null;
  /** 選択中の出力デバイスが抜去されて、返送を鳴らしていない状態。 */
  output_missing: boolean;
  /** 今つながっている MIDI 入力デバイス。 */
  midi_inputs: MidiDevice[];
  /** 親機へ送る MIDI 入力デバイス。null は「MIDI なし」。送るかどうかは send_muted に従う。 */
  selected_midi_input_id: string | null;
  /** 選択中の MIDI 入力デバイスが抜去されたか開けず、MIDI を送っていない状態。 */
  midi_input_missing: boolean;
}

// ---------------------------------------------------------------------------
// UI からエンジンへのコマンド
// ---------------------------------------------------------------------------

/** 離散コマンドの共通部分。エンジンは適用後に applied_revision を ACK で返す。 */
interface DiscreteCommandBase {
  request_id: string;
  entity_id: string;
  /** UI が表示している entity の revision。古ければエンジンが REVISION_CONFLICT で拒否する。 */
  expected_revision: number;
}

/** 離散コマンドの本体（request_id と revision を除いた部分）。 */
export type DiscreteCommandBody =
  | { type: "create_session" }
  | { type: "end_session" }
  | { type: "set_channel_mute"; muted: boolean }
  | { type: "set_master_mute"; muted: boolean }
  | { type: "approve_participant" }
  | { type: "reject_participant" }
  | { type: "remove_strip" }
  | { type: "join"; invite: string }
  | { type: "leave" }
  | { type: "select_input"; device_id: string | null }
  /** 親機へ送る MIDI 入力デバイスを選ぶ（子機）。null は「MIDI なし」。 */
  | { type: "select_midi_input"; device_id: string | null }
  | { type: "set_send_mute"; muted: boolean }
  | { type: "set_input_channels"; channels: 1 | 2 }
  | { type: "set_app_audio"; enabled: boolean }
  | { type: "stage_routing"; config: RoutingConfig }
  | { type: "commit_routing"; approve_feedback: boolean }
  | { type: "discard_routing" }
  | { type: "set_route_mute"; muted: boolean }
  | { type: "select_output"; device_id: string | null }
  | { type: "set_return_mute"; muted: boolean }
  | { type: "set_latency_target"; target_ms: number }
  | { type: "set_external_output_config"; config: ExternalOutputConfig }
  | { type: "set_external_output_key"; key: string }
  | { type: "set_external_output_running"; running: boolean }
  | { type: "test_external_output" }
  | { type: "rescan_plugins" }
  | { type: "open_plugin_editor"; insert_id: string }
  /** 失敗した挿入か音源を、挿し直さずに読み込み直す。entity_id は "plugins"。 */
  | { type: "reload_plugin"; insert_id: string }
  /** プラグインを信頼済み（インプロセス）にするか、アウトオブプロセスに戻す。entity_id は "plugins"。 */
  | { type: "set_plugin_trusted"; plugin_id: string; trusted: boolean }
  /** すべての MIDI の入力の発音中のノートを止める。entity_id は "plugins"。 */
  | { type: "midi_panic" }
  | { type: "set_recorder_config"; config: RecorderConfig }
  | { type: "set_recording"; recording: boolean }
  | { type: "load_media"; path: string }
  | { type: "set_media_transport"; transport: MediaTransport }
  | { type: "seek_media"; position_ms: number }
  | { type: "set_media_target"; target: string }
  | { type: "refresh_media_library" }
  | { type: "revoke_invite" }
  /** entity_id は "video"。 */
  | { type: "add_video_source"; source_id: string; config: VideoSourceConfig }
  /** entity_id はソース。捕まえる対象を変えると状態は PENDING からやり直す。 */
  | { type: "set_video_source"; config: VideoSourceConfig }
  /** entity_id はソース。すべてのシーンからそのソースのレイヤーも消える。 */
  | { type: "remove_video_source" }
  /** entity_id は "video"。 */
  | { type: "add_video_scene"; scene_id: string; config: VideoSceneConfig }
  /** entity_id はシーン。プログラム以外のシーンの編集は、切り替えるまで出力に出ない。 */
  | { type: "set_video_scene"; config: VideoSceneConfig }
  /** entity_id はシーン。プログラムのシーンは消せない（INVALID_STATE）。 */
  | { type: "remove_video_scene" }
  /** entity_id は "video"。null は黒の画面にする。 */
  | { type: "set_program_scene"; scene_id: string | null }
  /** entity_id は "video"。 */
  | { type: "set_video_canvas"; canvas: VideoCanvas }
  /**
   * entity_id は "video"。プレビュー（video_preview）を購読するか、やめる。Production Editor の窓が
   * 開いたら購読し、閉じたらやめる。revision は進まず、ack は今の revision を返す。
   */
  | { type: "set_video_preview"; enabled: boolean }
  /**
   * entity_id は "video"。自動の再起動の上限を超えて止めた（FAILED の）映像のプロセスを、回数を数え直して
   * 起動し直す。revision は進まず、ack は今の revision を返す。
   */
  | { type: "restart_video_process" }
  /**
   * entity_id は "video_recorder"。番組の映像の録画を開始か停止する。録画中はキャンバスを変えられない
   * （set_video_canvas は INVALID_STATE）。開始に失敗しても受け付け、STOPPED のまま last_result で示す。
   */
  | { type: "set_video_recording"; recording: boolean }
  | { type: "check_update" }
  | { type: "apply_update" }
  /** entity_id は "video_output"。止めている間だけ変えられる（それ以外は INVALID_STATE）。 */
  | { type: "set_video_output_config"; config: VideoOutputConfig }
  /**
   * entity_id は "video_output"。passphrase は 10〜79 文字。止めている間だけ変えられる。エンジンが DPAPI で
   * 保存し、video_output_updated には設定済みかどうかだけが載る。
   */
  | { type: "set_video_output_passphrase"; passphrase: string }
  /**
   * entity_id は "video_output"。宛先か passphrase が未設定なら開始は INVALID_STATE。開始は CONNECTING に
   * なり、接続の結果は video_output_updated と notice で届く。
   */
  | { type: "set_video_output_running"; running: boolean }
  /** entity_id は "video_output"。止めている間だけ行える。結果は last_result と notice で届く。 */
  | { type: "test_video_output" }
  /**
   * entity_id は "diagnostics"。診断レポートを作り、置いた場所をエクスプローラーで開く。
   * 作成中は INVALID_STATE で拒否される。
   */
  | { type: "create_diagnostic_report" };

/** 離散コマンド。 */
export type DiscreteCommand = DiscreteCommandBase & DiscreteCommandBody;

/**
 * 連続値のコマンド。フェーダーや送信レベルなどに使う。
 * 送り元の UI と entity ごとのシーケンス番号で後勝ちにし、エンジンは gain_ack で適用を知らせる。
 */
export interface SetGainCommand {
  type: "set_gain";
  entity_id: string;
  seq: number;
  gain_db: GainDb;
  /**
   * 送り元の UI のインスタンスの ID。画面を作るたびに新しい値を振り、seq を 1 から数え直す。
   * 開き直した画面の seq を、前の画面の seq と比べて捨てられないようにするため
   * （docs/adr/0044-ui-instance-namespace.md）。
   */
  origin: string;
}

/**
 * レイヤーの位置と大きさのドラッグ。set_gain と同じく、送り元とレイヤーごとの seq で後勝ちにし、
 * エンジンは video_layer_geometry_ack で適用を知らせる。entity_id はレイヤーの layer_id。
 */
export interface SetVideoLayerGeometryCommand {
  type: "set_video_layer_geometry";
  entity_id: string;
  seq: number;
  geometry: VideoLayerGeometry;
  origin: string;
}

/** UI からエンジンへのメッセージ。 */
export type UiToEngineMessage =
  DiscreteCommand | SetGainCommand | SetVideoLayerGeometryCommand | { type: "hello" };

// ---------------------------------------------------------------------------
// エンジンから UI へのメッセージ
// ---------------------------------------------------------------------------

/** 離散コマンドの適用完了。 */
export interface AckMessage {
  type: "ack";
  request_id: string;
  applied_revision: number;
}

/** 離散コマンドの拒否。 */
export interface RejectMessage {
  type: "reject";
  request_id: string;
  error_code: ErrorCode;
}

/** 連続値コマンドの適用完了。同じ送り元の seq 以下のコマンドがすべて適用済みであることを表す。 */
export interface GainAckMessage {
  type: "gain_ack";
  entity_id: string;
  seq: number;
  applied_revision: number;
  /** 適用した set_gain の送り元。接続を共有するほかの窓への応答を見分けるのに使う。 */
  origin: string;
}

/** レイヤーのドラッグの適用完了。applied_revision はレイヤーを持つシーンの revision。 */
export interface VideoLayerGeometryAckMessage {
  type: "video_layer_geometry_ack";
  entity_id: string;
  seq: number;
  applied_revision: number;
  origin: string;
}

/**
 * メーターの統計値。エンジンが 10〜30 Hz で送る。
 * levels は entity_id ごとのプリフェーダーのピーク（dBFS、null は無音）。
 */
export interface MetersMessage {
  type: "meters";
  levels: Record<string, number | null>;
}

/** 1 本の受信の統計値。null はまだ値がない（受信していない）ことを表す。 */
export interface LinkStat {
  /** 到着間隔の揺らぎから推定したジッター（ms）。 */
  jitter_ms: number | null;
  /** ジッターバッファにたまっている長さ（ms）。 */
  buffer_ms: number | null;
  /**
   * 直近の 1 区間（送信間隔）に再生したうち、遅れて届いて間に合わなかった割合（0〜1）。
   * 目標遅延を伸ばせば減る。
   */
  late_ratio: number | null;
  /**
   * 直近の 1 区間に再生したうち、届かずに補った割合（0〜1）。
   * 目標遅延を伸ばしても減らない（回線を見直す）。
   */
  loss_ratio: number | null;
}

/**
 * 受信の統計値。エンジンが 1 Hz ほどで送る。stats は entity_id ごとの値で、
 * 受信していないチャンネルは含まないことがある。
 */
export interface LinkStatsMessage {
  type: "link_stats";
  stats: Record<string, LinkStat>;
}

/** エンジンからの通知。UI はトーストで表示する。 */
export interface NoticeMessage {
  type: "notice";
  severity: "info" | "warning";
  /** 通知の種別。i18n のキー（notice.<code>）に対応する。 */
  code: string;
  /** 文言に埋め込む値（参加者名など）。 */
  params: Record<string, string>;
}

/**
 * 子機モードの既存の画面に、2 つ目の起動（招待 URL を開き直したなど）から招待が渡された。
 * 招待の入力欄に入れるだけで、自動では参加しない（docs/adr/0048-single-instance-forwarding.md）。
 */
export interface InviteReceivedMessage {
  type: "invite_received";
  /** 招待 URL か招待コード。 */
  invite: string;
}

/**
 * 映像のプロセスの状態が変わった。観測値なので revision を持たない。FAILED になったときは
 * notice（code は video_process_failed）も届く。
 */
export interface VideoProcessUpdatedMessage {
  type: "video_process_updated";
  state: VideoProcessState;
}

/**
 * 番組の映像のプレビュー。set_video_preview で購読している間、最大 10 fps で届く。観測値なので
 * revision を持たない。Production Editor の窓以外は無視する（docs/adr/0046-video-architecture.md）。
 */
export interface VideoPreviewMessage {
  type: "video_preview";
  /** 480×270 の JPEG の Base64。createImageBitmap で Canvas に描く。 */
  jpeg: string;
}

/**
 * UI ホスト（親機モードの remote-pa）が pa-engine との経路を失った。pa-engine は送らない。
 * UI は表示しているエンジンの状態を捨て、停止と再接続中を表示する。つながり直したら UI ホストが画面を
 * 読み込み直し、hello からやり直させる（docs/adr/0052-engine-lost-and-unclean-exit.md）。
 */
export interface EngineLostMessage {
  type: "engine_lost";
}

/** エンジンから UI へのメッセージ。 */
export type EngineToUiMessage =
  | { type: "mixer_snapshot"; snapshot: MixerSnapshot }
  | { type: "client_snapshot"; snapshot: ClientSnapshot }
  | { type: "session_updated"; session: SessionInfo }
  | { type: "channel_updated"; channel: ChannelStrip }
  | { type: "channel_removed"; entity_id: string }
  | { type: "master_updated"; master: MasterStrip }
  | { type: "pending_updated"; pending: PendingParticipant[] }
  | { type: "client_updated"; client: ClientSnapshot }
  | { type: "routing_updated"; routing: RoutingInfo }
  | { type: "route_level_updated"; level: RouteLevel }
  | { type: "external_output_updated"; external_output: ExternalOutput }
  | { type: "plugins_updated"; plugins: PluginsInfo }
  | { type: "plugin_catalog_page"; generation: number; offset: number; plugins: PluginEntry[] }
  | { type: "recorder_updated"; recorder: Recorder }
  | { type: "media_player_updated"; media_player: MediaPlayer }
  | { type: "media_library_updated"; files: MediaFile[] }
  | { type: "video_updated"; video: VideoInfo }
  | { type: "video_source_updated"; source: VideoSource }
  | { type: "video_source_removed"; entity_id: string }
  | { type: "video_scene_updated"; scene: VideoScene }
  | { type: "video_scene_removed"; entity_id: string }
  | VideoLayerGeometryAckMessage
  | { type: "update_updated"; update: UpdateInfo }
  | { type: "diagnostics_updated"; diagnostics: DiagnosticsInfo }
  | AckMessage
  | RejectMessage
  | GainAckMessage
  | MetersMessage
  | LinkStatsMessage
  | NoticeMessage
  | InviteReceivedMessage
  | VideoProcessUpdatedMessage
  | { type: "video_recorder_updated"; recorder: VideoRecorder }
  | VideoPreviewMessage
  | EngineLostMessage
  | { type: "video_output_updated"; output: VideoOutput };
