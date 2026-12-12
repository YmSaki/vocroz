// SPDX-License-Identifier: AGPL-3.0-only
// 親機モードのフェイクエンジン。pa-engine の代わりに、ミキサー画面の操作を受けて状態を返す。
// 状態遷移は本物のエンジンを簡略化したもので、画面の開発と手動の確認に使う。

import type {
  MidiDevice,
  ChannelStrip,
  ConnectionState,
  DiscreteCommand,
  LinkStat,
  MasterStrip,
  MixerSnapshot,
  OutputDevice,
  PendingParticipant,
  RouteLevel,
  SessionInfo,
  SetGainCommand,
  SignalState,
  UiToEngineMessage,
} from "../messages";
import { FakeEngineBase, type FakeEngineOptions } from "./fake-engine-base";
import { FakeExternalOutput, kFakeExternalOutputTestMs } from "./fake-external-output";
import { FakeMedia } from "./fake-media";
import { FakePlugins, type PluginSlot } from "./fake-plugins";
import { FakeRouting } from "./fake-routing";
import { FakeDiagnostics } from "./fake-diagnostics";
import { FakeUpdate } from "./fake-update";
import { FakeVideo, isVideoCommand } from "./fake-video";
import { isVideoOutputCommand } from "./fake-video-output";

/** フェイクエンジンの初期状態の種類。demo は画面を一通り確かめられる参加者をあらかじめ置く。 */
export type MixerScenario = "demo" | "empty";

/** 親機モードのフェイクエンジンの設定。 */
export interface FakeMixerEngineOptions extends FakeEngineOptions {
  scenario?: MixerScenario;
}

const kSessionId = "session";
const kMasterId = "master";
const kRoutingId = "routing";
const kPluginsId = "plugins";
/** 再スキャンにかかる時間（ms）。スキャン中の表示を画面で確かめられる長さにする。 */
const kFakeScanMs = 1500;
const kExternalOutputId = "external_output";
const kRecorderId = "recorder";
const kMediaPlayerId = "media_player";
/** 招待 URL の例。HTTPS の /join#<コード> の形（docs/adr/0006-invite-url-scheme.md）。 */
const kInviteUrl = "https://vocroz.example/join#7KQ2-M9XD";
/** 招待を失効させたあとに順に発行する招待 URL の例。差し替わったことが画面で分かるように変える。 */
const kReissuedInviteUrls: readonly string[] = [
  "https://vocroz.example/join#4HNW-P3TC",
  "https://vocroz.example/join#9RFB-X6LE",
];

/** 状態遷移の待ち時間（ms）。画面で遷移を目で追える長さにする。 */
const kCreateDelayMs = 400;
const kConnectDelayMs = 800;
const kUnmuteDelayMs = 2500;
const kResumeDelayMs = 200;
const kJoinRequestDelayMs = 2000;
/** 受信の統計値を送る周期（ms）。エンジンと同じく 1 Hz ほどにする。 */
const kLinkStatsIntervalMs = 1000;
/** エンジンが受け付ける目標遅延の範囲（ms）。control-protocol の kMinLatencyTargetMs と kMaxLatencyTargetMs と同じ値。 */
const kMinLatencyTargetMs = 10;
const kMaxLatencyTargetMs = 250;

function channel(
  index: number,
  name: string,
  connection: Exclude<ConnectionState, "PENDING">,
  signal: SignalState | null,
  overrides: Partial<ChannelStrip> = {},
): ChannelStrip {
  return {
    entity_id: `ch${index}`,
    revision: 1,
    participant_id: `p${index}`,
    name,
    short_id: `#${String(index).padStart(2, "0")}`,
    connection_state: connection,
    signal_state: connection === "CONNECTED" ? signal : null,
    // 新しい参加者のチャンネルは必ずミュートから始める（爆音防止）。
    send_muted: true,
    channel_muted: true,
    gain_db: 0,
    source_kind: "MICROPHONE",
    channel_count: 1,
    source_number: 1,
    error_code: null,
    // 返送モニターも初期値は OFF（ミュート）。
    return_muted: true,
    ...overrides,
  };
}

// 選べる出力デバイス。"broken" は開けないデバイスとして DEVICE_UNAVAILABLE を再現する。
const kDefaultOutput: OutputDevice = { id: "usb", name: "スピーカー (USB Audio Interface)" };
const kMidiDevices: MidiDevice[] = [{ id: "fake-midi-keyboard", name: "Demo MIDI Keyboard" }];

const kOutputDevices: OutputDevice[] = [
  kDefaultOutput,
  { id: "onboard", name: "スピーカー (Realtek)" },
  { id: "broken", name: "HDMI (開けないデバイス)" },
];

/** フェイクエンジンが自分で持つ部分。ルーティング、外部出力、録音とメディアプレイヤーは別のクラスが持つ。 */
type OwnState = Omit<
  MixerSnapshot,
  "routing" | "external_output" | "recorder" | "media_player" | "media_library"
>;

function initialSnapshot(scenario: MixerScenario): OwnState {
  const master: MasterStrip = {
    entity_id: kMasterId,
    revision: 1,
    gain_db: 0,
    // 起動時は Master もミュートから始める。
    master_muted: true,
    master_mute_reason: "OPERATOR",
  };
  const session: SessionInfo = {
    entity_id: kSessionId,
    revision: 1,
    name: "",
    state: "IDLE",
    error_code: null,
    invite_url: null,
    output_device_state: "OPEN",
    output_device_name: kDefaultOutput.name,
    output_device_id: kDefaultOutput.id,
    output_devices: kOutputDevices,
    latency_target_ms: 20,
    // 親機につないだ MIDI キーボード。音源へ送る MIDI の経路の送り元として選べる。
    midi_devices: kMidiDevices,
  };
  if (scenario === "empty") return { session, channels: [], master, pending: [] };
  return {
    session: {
      ...session,
      name: "日曜リハーサル",
      state: "ACTIVE",
      invite_url: kInviteUrl,
    },
    channels: [
      channel(1, "Vo 山田", "CONNECTED", "RECEIVING", { send_muted: false }),
      channel(2, "Gt 佐藤", "CONNECTED", "PAUSED"),
      channel(3, "Ba 鈴木", "RECONNECTING", null, { send_muted: false }),
      channel(4, "Dr 田中", "CONNECTED", "NO_SIGNAL", { send_muted: false }),
      channel(5, "Key 高橋", "LOST", null),
      channel(6, "Cho 伊藤", "CONNECTED", "RECEIVING", { send_muted: false, gain_db: null }),
      channel(7, "Sax 中村", "FAILED", null, { error_code: "UNREACHABLE" }),
      // 1 台の子機の 2 つ目の入力（PC のアプリ音声をステレオで送る）。
      channel(8, "Vo 山田", "CONNECTED", "RECEIVING", {
        participant_id: "p1",
        short_id: "#01",
        send_muted: false,
        source_kind: "APP_AUDIO",
        channel_count: 2,
      }),
    ],
    master,
    pending: [{ entity_id: "pending1", revision: 1, name: "Tp 渡辺", short_id: "#08" }],
  };
}

/** 親機モードのフェイクエンジン。 */
export class FakeMixerEngine extends FakeEngineBase {
  private state: OwnState;
  /** ルーティングは空（バスも追加の出力もない）から始める。 */
  private readonly routing = new FakeRouting(kRoutingId);
  /** 外部出力は停止から始める。 */
  private readonly externalOutput = new FakeExternalOutput(kExternalOutputId);
  /** プラグインは開発用の一覧から始める。 */
  private readonly plugins = new FakePlugins(kPluginsId);
  /** 録音は止まり、プレイヤーはファイルなしから始める。 */
  private readonly media = new FakeMedia(kRecorderId, kMediaPlayerId);
  /** 次の録音の開始で、空き容量が足りない状況を再現するか。 */
  private nextRecordingDiskFull = false;
  private nextIndex: number;
  private sinceLinkStatsMs = 0;
  /** 失効のあとに発行した招待の数。次に知らせる URL を選ぶ。 */
  private reissuedInvites = 0;
  /** エンジンの停止を再現している間は true。UI からのメッセージに応えない。 */
  private stopped = false;
  /** 更新の確認と適用（本物では remote-pa が受け持つ）。 */
  readonly updates: FakeUpdate;
  /** 診断レポートの作成（本物では remote-pa が受け持つ）。 */
  readonly diagnostics: FakeDiagnostics;
  /** 映像（Production Editor の相手）。デモではソースとシーンを置いておく。 */
  readonly video: FakeVideo;

  constructor(options: FakeMixerEngineOptions = {}) {
    super(options);
    const scenario = options.scenario ?? "demo";
    this.state = initialSnapshot(scenario);
    this.nextIndex = 9;
    // デモでは更新が見つかっている状態から始め、セッション中の適用の拒否を確かめられるようにする。
    this.video = new FakeVideo((message) => this.emit(message), this.timers, scenario === "demo");
    this.diagnostics = new FakeDiagnostics(this.timers, (message) => this.emit(message));
    this.updates = new FakeUpdate(
      this.timers,
      (message) => this.emit(message),
      scenario === "demo" ? "1.0.1" : null,
    );
  }

  /** 現在の状態（テストでの確認用）。 */
  snapshot(): MixerSnapshot {
    return {
      ...this.state,
      routing: this.routing.info(),
      external_output: this.externalOutput.info(),
      recorder: this.media.recorder(),
      media_player: this.media.player(),
      media_library: this.media.library(),
    };
  }

  /** 次の録音の開始を、空き容量の不足で失敗させる。 */
  simulateDiskFullOnStart(): void {
    this.nextRecordingDiskFull = true;
  }

  /** 録音中にディスクがいっぱいになったことを再現する。録音は止まり、ライブの音声は流れ続ける。 */
  simulateRecordingFailed(): void {
    if (!this.media.failRecording()) return;
    this.emitRecorder();
    this.emitMediaLibrary();
    this.emit({ type: "notice", severity: "warning", code: "recording_failed", params: {} });
  }

  /** 録音の書き込みの遅れによる欠落を再現する。 */
  simulateDroppedFrames(ms: number): void {
    if (this.media.dropFrames(ms)) this.emitRecorder();
  }

  /** 出力デバイスの抜去を再現する。エンジンは別のデバイスに切り替えず、Master を安全ミュートにする。 */
  simulateOutputLost(): void {
    // 出力デバイスの状態は観測値なので revision を進めない。SAFETY のミュートはコマンドで変えられる値を
    // エンジンが変えるので revision を進め、ミュートを知らないまま押した解除を REVISION_CONFLICT にする。
    this.updateSession({ output_device_state: "LOST", output_device_name: null }, false);
    this.updateMaster({ master_muted: true, master_mute_reason: "SAFETY" });
    this.emit({ type: "notice", severity: "warning", code: "output_lost", params: {} });
  }

  /**
   * エンジンの異常終了を再現する。本物では UI ホスト（remote-pa）がパイプの切断を見て engine_lost を
   * 送るので、ここでも同じメッセージを送り、再起動するまで UI からのメッセージに応えない。
   */
  simulateEngineCrash(): void {
    this.stopped = true;
    this.emit({ type: "engine_lost" });
  }

  /**
   * エンジンの再起動と再接続を再現する。再起動したエンジンはセッションもチャンネルもなく、Master を
   * ミュートした初期状態から始まる。本物では UI ホストが画面を読み込み直し、画面が hello を送って
   * スナップショットを受け取るので、ここではその応答をそのまま送る（ルーティングなどは簡略のため残す）。
   */
  simulateEngineRestart(): void {
    this.stopped = false;
    this.state = initialSnapshot("empty");
    // 映像の番組は保存した値から戻り、映像のプロセスとプレビューの購読はなくなる。
    this.video.restartEngine();
    this.sendFullState();
  }

  /** 挿入のプラグインが処理中に失敗したことを再現する。経路は無音になり、読み込み直すまで戻らない。 */
  simulatePluginFailure(insertId: string): void {
    this.plugins.fail(insertId);
    this.emitPlugins();
  }

  /** 参加の申請を再現する。 */
  simulateJoinRequest(name: string): void {
    const index = this.nextIndex++;
    const participant: PendingParticipant = {
      entity_id: `pending${index}`,
      revision: 1,
      name,
      short_id: `#${String(index).padStart(2, "0")}`,
    };
    this.state = { ...this.state, pending: [...this.state.pending, participant] };
    this.emit({ type: "pending_updated", pending: this.state.pending });
    this.emit({ type: "notice", severity: "info", code: "join_request", params: { name } });
  }

  /**
   * 参加者の接続状態の変化を再現する。
   * @param entityId チャンネル
   * @param connection 新しい接続状態
   * @param signal 新しい信号状態（CONNECTED のときだけ）
   */
  simulateConnection(
    entityId: string,
    connection: Exclude<ConnectionState, "PENDING">,
    signal: SignalState | null = null,
  ): void {
    // 接続状態と信号状態は観測値なので revision を進めない（その最中のミュートを衝突させないため）。
    this.updateChannel(
      entityId,
      {
        connection_state: connection,
        signal_state: connection === "CONNECTED" ? signal : null,
      },
      false,
    );
  }

  /**
   * 受信の統計値を送る。信号を受けているチャンネルだけに、それらしい揺らぎ、バッファの長さ、
   * 遅着と欠損の割合を付ける。
   * バッファは目標遅延を上限にして、揺らぎの数倍をためている様子を再現する。
   */
  sendLinkStats(): void {
    const stats: Record<string, LinkStat> = {};
    const limit = this.state.session.latency_target_ms;
    for (const c of this.state.channels) {
      if (c.connection_state !== "CONNECTED") continue;
      if (c.signal_state !== "RECEIVING") {
        stats[c.entity_id] = {
          jitter_ms: null,
          buffer_ms: null,
          late_ratio: null,
          loss_ratio: null,
        };
        continue;
      }
      const jitter = 1 + this.random() * 5;
      // 遅着は揺らぎが大きいほど増え、欠損は揺らぎと関係なくまれに起きる様子にする。
      stats[c.entity_id] = {
        jitter_ms: jitter,
        buffer_ms: Math.min(limit, 5 + jitter * 3),
        late_ratio: (jitter / 6) * 0.03,
        loss_ratio: this.random() * 0.005,
      };
    }
    this.emit({ type: "link_stats", stats });
  }

  protected override onMeterTick(intervalMs: number): void {
    this.video.tick(intervalMs);
    const tick = this.media.tick(intervalMs);
    if (tick.recorder) this.emitRecorder();
    if (tick.player) this.emitMediaPlayer();
    this.sinceLinkStatsMs += intervalMs;
    if (this.sinceLinkStatsMs < kLinkStatsIntervalMs) return;
    this.sinceLinkStatsMs = 0;
    this.sendLinkStats();
  }

  protected receive(message: UiToEngineMessage): void {
    if (this.stopped) return;
    switch (message.type) {
      case "hello":
        this.sendFullState();
        return;
      case "create_diagnostic_report": {
        const change = this.diagnostics.apply(message);
        if (!change.ok) return this.reject(message, change.error);
        this.ack(message, change.revision);
        this.emit({ type: "diagnostics_updated", diagnostics: this.diagnostics.info() });
        return;
      }
      case "check_update":
      case "apply_update": {
        const change = this.updates.apply(message, this.state.session.state !== "IDLE");
        if (!change.ok) return this.reject(message, change.error);
        this.ack(message, change.revision);
        this.emit({ type: "update_updated", update: this.updates.info() });
        return;
      }
      case "set_gain":
        this.applyGain(message);
        return;
      case "create_session":
      case "end_session":
      case "revoke_invite":
      case "set_channel_mute":
      case "set_master_mute":
      case "approve_participant":
      case "reject_participant":
      case "remove_strip":
      case "select_output":
      case "stage_routing":
      case "commit_routing":
      case "discard_routing":
      case "set_route_mute":
      case "set_latency_target":
      case "set_return_mute":
      case "set_external_output_config":
      case "set_external_output_key":
      case "set_external_output_running":
      case "test_external_output":
      case "rescan_plugins":
      case "open_plugin_editor":
      case "reload_plugin":
      case "set_plugin_trusted":
      case "midi_panic":
      case "set_recorder_config":
      case "set_recording":
      case "load_media":
      case "set_media_transport":
      case "seek_media":
      case "set_media_target":
      case "refresh_media_library":
        this.applyCommand(message);
        return;
      case "join":
      case "leave":
      case "select_input":
      case "set_send_mute":
      case "set_input_channels":
      case "set_app_audio":
        this.reject(message, "INVALID_STATE");
        return;
      case "add_video_source":
      case "set_video_source":
      case "remove_video_source":
      case "add_video_scene":
      case "set_video_scene":
      case "remove_video_scene":
      case "set_program_scene":
      case "set_video_canvas":
      case "set_video_preview":
      case "restart_video_process":
      case "set_video_output_config":
      case "set_video_output_passphrase":
      case "set_video_output_running":
      case "test_video_output":
        this.applyCommand(message);
        return;
      case "set_video_recording":
        this.reject(message, "INVALID_STATE");
        return;
      case "set_video_layer_geometry":
        this.video.setLayerGeometry(message, !this.dropAcks);
        return;
    }
  }

  protected meterLevels(): Record<string, number | null> {
    const levels: Record<string, number | null> = {};
    let masterLevel: number | null = null;
    for (const c of this.state.channels) {
      // プリフェーダーのメーター。親機のチャンネルミュート中もデータは届くので、入力を監視できる。
      const receiving = c.connection_state === "CONNECTED" && c.signal_state === "RECEIVING";
      const level = receiving ? this.signalLevel(-18) : null;
      levels[c.entity_id] = level;
      if (level !== null && !c.channel_muted && c.gain_db !== null) {
        const post = level + c.gain_db;
        masterLevel = masterLevel === null ? post : Math.max(masterLevel, post);
      }
    }
    const master = this.state.master;
    levels[master.entity_id] =
      master.master_muted || masterLevel === null || master.gain_db === null
        ? null
        : Math.min(0, masterLevel + master.gain_db);
    return levels;
  }

  /** hello への応答。全状態のスナップショットを送る。 */
  private sendFullState(): void {
    this.emit({ type: "mixer_snapshot", snapshot: this.snapshot() });
    // プラグインの状態と一覧はスナップショットに入らないので、続けて送る（pa-engine と同じ順）。
    this.emitPlugins();
    this.emitPluginCatalog();
    // 映像のソースとシーンも 1 つずつのイベントで続けて送る（pa-engine と同じ順）。
    this.video.sendAll();
    // 本物では remote-pa が hello に応えて送る。
    this.emit({ type: "update_updated", update: this.updates.info() });
    this.emit({ type: "diagnostics_updated", diagnostics: this.diagnostics.info() });
  }

  private applyGain(message: SetGainCommand): void {
    if (this.routing.level(message.entity_id) !== undefined) {
      this.applyRouteGain(message);
      return;
    }
    const target =
      message.entity_id === kMasterId
        ? this.state.master
        : this.state.channels.find((c) => c.entity_id === message.entity_id);
    if (target === undefined) return;
    // 連続値は seq の後勝ちで、revision を進めない（離散操作の expected_revision と衝突させないため）。
    if (message.entity_id === kMasterId) this.updateMaster({ gain_db: message.gain_db }, false);
    else this.updateChannel(message.entity_id, { gain_db: message.gain_db }, false);
    if (this.dropAcks) return;
    this.emit({
      type: "gain_ack",
      entity_id: message.entity_id,
      seq: message.seq,
      applied_revision: target.revision,
      origin: message.origin,
    });
  }

  private applyRouteGain(message: SetGainCommand): void {
    const level = this.routing.setGain(message.entity_id, message.gain_db);
    if (level === undefined) return;
    this.emitRouteLevel(level);
    if (this.dropAcks) return;
    this.emit({
      type: "gain_ack",
      entity_id: message.entity_id,
      seq: message.seq,
      applied_revision: level.revision,
      origin: message.origin,
    });
  }

  private applyCommand(command: DiscreteCommand): void {
    const revision = this.revisionOf(command.entity_id);
    if (revision === undefined) {
      this.reject(command, "NOT_FOUND");
      return;
    }
    if (revision !== command.expected_revision) {
      this.reject(command, "REVISION_CONFLICT");
      return;
    }
    switch (command.type) {
      case "create_session":
        if (this.state.session.state !== "IDLE") return this.reject(command, "INVALID_STATE");
        this.ack(command, this.updateSession({ state: "CREATING", name: "新しいセッション" }));
        this.later(() => {
          // 作成の完了はエンジンの処理の進行で、コマンドで変えた値ではないので revision を進めない。
          this.updateSession({ state: "READY", invite_url: kInviteUrl }, false);
          this.later(() => this.simulateJoinRequest("Vo 小林"), kJoinRequestDelayMs);
        }, kCreateDelayMs);
        return;
      case "end_session":
        if (this.state.session.state !== "READY" && this.state.session.state !== "ACTIVE") {
          return this.reject(command, "INVALID_STATE");
        }
        this.ack(command, this.updateSession({ state: "ENDING", invite_url: null }));
        this.later(() => {
          const removed = this.state.channels.map((c) => c.entity_id);
          for (const id of removed) this.emit({ type: "channel_removed", entity_id: id });
          this.state = { ...this.state, channels: [], pending: [] };
          // バスや出力の構成はセッションをまたいで残し、消えたストリップへの参照だけを片付ける。
          let routingChanged = false;
          for (const id of removed)
            routingChanged = this.routing.forgetStrip(id, []) || routingChanged;
          if (routingChanged) this.emitRouting();
          this.syncMediaWithRouting();
          this.emit({ type: "pending_updated", pending: [] });
          this.updateMaster({ master_muted: true, master_mute_reason: "OPERATOR" });
          this.updateSession({ state: "IDLE", name: "" }, false);
        }, kCreateDelayMs);
        return;
      case "revoke_invite":
        this.revokeInvite(command);
        return;
      case "set_channel_mute":
        this.ack(command, this.updateChannel(command.entity_id, { channel_muted: command.muted }));
        return;
      case "set_return_mute":
        this.ack(command, this.updateChannel(command.entity_id, { return_muted: command.muted }));
        return;
      case "set_master_mute":
        // SAFETY のミュートも、解除はオペレーターの明示的な操作だけで行う。
        this.ack(
          command,
          this.updateMaster({
            master_muted: command.muted,
            master_mute_reason: command.muted ? "OPERATOR" : null,
          }),
        );
        return;
      case "approve_participant":
        this.approve(command);
        return;
      case "select_output":
        this.selectOutput(command, command.device_id);
        return;
      case "reject_participant":
        this.removePending(command.entity_id);
        this.ack(command, revision + 1);
        return;
      case "remove_strip": {
        const strip = this.state.channels.find((c) => c.entity_id === command.entity_id);
        if (strip?.connection_state !== "LOST" && strip?.connection_state !== "FAILED") {
          return this.reject(command, "INVALID_STATE");
        }
        this.state = {
          ...this.state,
          channels: this.state.channels.filter((c) => c.entity_id !== command.entity_id),
        };
        this.ack(command, revision + 1);
        this.emit({ type: "channel_removed", entity_id: command.entity_id });
        if (this.routing.forgetStrip(command.entity_id, this.stripIds())) this.emitRouting();
        this.syncMediaWithRouting();
        this.refreshSessionState();
        return;
      }
      case "stage_routing":
        if (command.entity_id !== kRoutingId) return this.reject(command, "INVALID_STATE");
        // ステージングは検証の結果を示すための段階なので、問題のある構成も受け付ける。
        this.ack(command, this.routing.stage(command.config, this.stripIds()));
        this.emitRouting();
        return;
      case "commit_routing":
      case "discard_routing": {
        if (command.entity_id !== kRoutingId) return this.reject(command, "INVALID_STATE");
        const result =
          command.type === "commit_routing"
            ? this.routing.commit(command.approve_feedback, this.stripIds())
            : this.routing.discard();
        if (!result.ok) {
          this.reject(command, result.error);
          // 検証し直した結果が変わっていることがあるので、理由を画面が示せるよう知らせる。
          this.emitRouting();
          return;
        }
        this.ack(command, result.revision);
        this.emitRouting();
        // 適用した挿入の読み込みの状態が変わる。
        if (command.type === "commit_routing") this.emitPlugins();
        this.stopExternalOutputWithoutSource();
        this.syncMediaWithRouting();
        return;
      }
      case "set_route_mute": {
        const level = this.routing.setMute(command.entity_id, command.muted);
        if (level === undefined) return this.reject(command, "INVALID_STATE");
        this.ack(command, level.revision);
        this.emitRouteLevel(level);
        return;
      }
      case "set_latency_target":
        if (command.entity_id !== kSessionId) return this.reject(command, "INVALID_STATE");
        if (command.target_ms < kMinLatencyTargetMs || command.target_ms > kMaxLatencyTargetMs) {
          return this.reject(command, "INVALID_STATE");
        }
        this.ack(command, this.updateSession({ latency_target_ms: command.target_ms }));
        return;
      case "set_external_output_config":
      case "set_external_output_key":
      case "set_external_output_running":
      case "test_external_output":
        this.applyExternalOutput(command);
        return;
      case "rescan_plugins":
        if (command.entity_id !== kPluginsId) return this.reject(command, "INVALID_STATE");
        this.plugins.startScan();
        this.ack(command, this.plugins.revision());
        this.emitPlugins();
        this.later(() => {
          this.plugins.finishScan();
          this.emitPlugins();
          this.emitPluginCatalog();
        }, kFakeScanMs);
        return;
      case "midi_panic":
        // 鳴らす音を持たないので、受け付けたことだけを返す（pa-engine は全 MIDI 入力に Panic を求める）。
        if (command.entity_id !== kPluginsId) return this.reject(command, "INVALID_STATE");
        this.ack(command, this.plugins.revision());
        return;
      case "open_plugin_editor": {
        if (command.entity_id !== kPluginsId) return this.reject(command, "INVALID_STATE");
        const error = this.plugins.checkEditor(this.appliedInserts(), command.insert_id);
        if (error !== null) return this.reject(command, error);
        // ブラウザではウィンドウを開けないので、開けなかったときの通知を出す（pa-engine と同じ形）。
        this.ack(command, this.plugins.revision());
        const insert = this.appliedInserts().find((i) => i.entity_id === command.insert_id);
        this.emit({
          type: "notice",
          severity: "warning",
          code: "plugin_editor_failed",
          params: { name: this.plugins.nameOf(insert?.plugin_id ?? command.insert_id) },
        });
        return;
      }
      case "reload_plugin": {
        if (command.entity_id !== kPluginsId) return this.reject(command, "INVALID_STATE");
        const error = this.plugins.reload(this.appliedInserts(), command.insert_id);
        if (error !== null) return this.reject(command, error);
        this.ack(command, this.plugins.revision());
        this.emitPlugins();
        return;
      }
      case "set_plugin_trusted": {
        if (command.entity_id !== kPluginsId) return this.reject(command, "INVALID_STATE");
        const error = this.plugins.setTrusted(command.plugin_id, command.trusted);
        if (error !== null) return this.reject(command, error);
        this.ack(command, this.plugins.revision());
        this.emitPlugins();
        return;
      }
      case "set_recorder_config":
      case "set_recording":
      case "load_media":
      case "set_media_transport":
      case "seek_media":
      case "set_media_target":
      case "refresh_media_library":
        this.applyMedia(command);
        return;
      case "add_video_source":
      case "set_video_source":
      case "remove_video_source":
      case "add_video_scene":
      case "set_video_scene":
      case "remove_video_scene":
      case "set_program_scene":
      case "set_video_canvas":
      case "set_video_preview":
      case "restart_video_process": {
        if (!isVideoCommand(command)) return;
        const change = this.video.apply(command);
        // pa-engine と同じく、状態の知らせ（apply の中で送る）の後に ACK を返す。
        if (!change.ok) return this.reject(command, change.error);
        this.ack(command, change.revision);
        return;
      }
      case "set_video_output_config":
      case "set_video_output_passphrase":
      case "set_video_output_running":
      case "test_video_output": {
        if (!isVideoOutputCommand(command) || command.entity_id !== "video_output") {
          return this.reject(command, "INVALID_STATE");
        }
        const change = this.video.output.apply(command);
        if (!change.ok) return this.reject(command, change.error);
        this.ack(command, change.revision);
        return;
      }
      case "join":
      case "leave":
      case "select_input":
      case "set_send_mute":
      case "set_input_channels":
      case "set_app_audio":
        this.reject(command, "INVALID_STATE");
        return;
    }
  }

  private approve(command: DiscreteCommand): void {
    const participant = this.state.pending.find((p) => p.entity_id === command.entity_id);
    if (participant === undefined) return this.reject(command, "NOT_FOUND");
    this.removePending(participant.entity_id);
    const index = this.nextIndex++;
    const strip = channel(index, participant.name, "CONNECTING", null, {
      short_id: participant.short_id,
    });
    this.state = { ...this.state, channels: [...this.state.channels, strip] };
    this.ack(command, participant.revision + 1);
    this.emit({ type: "channel_updated", channel: strip });
    // 接続が確立したら、子機側が送信ミュートを解除するまでの流れを再現する。
    this.later(() => {
      this.simulateConnection(strip.entity_id, "CONNECTED", "PAUSED");
      this.refreshSessionState();
      this.later(() => {
        // 子機の送信ミュートは親機からは変えられない観測値なので、revision を進めない。
        this.updateChannel(strip.entity_id, { send_muted: false, signal_state: "RESUMING" }, false);
        this.later(
          () => this.updateChannel(strip.entity_id, { signal_state: "RECEIVING" }, false),
          kResumeDelayMs,
        );
      }, kUnmuteDelayMs);
    }, kConnectDelayMs);
  }

  private removePending(entityId: string): void {
    this.state = {
      ...this.state,
      pending: this.state.pending.filter((p) => p.entity_id !== entityId),
    };
    this.emit({ type: "pending_updated", pending: this.state.pending });
  }

  /** 接続中の参加者の有無で READY と ACTIVE を切り替える。 */
  private refreshSessionState(): void {
    const { state } = this.state.session;
    if (state !== "READY" && state !== "ACTIVE") return;
    const active = this.state.channels.some(
      (c) => c.connection_state === "CONNECTED" || c.connection_state === "RECONNECTING",
    );
    const next = active ? "ACTIVE" : "READY";
    if (next !== state) this.updateSession({ state: next }, false);
  }

  private revisionOf(entityId: string): number | undefined {
    if (entityId === kSessionId) return this.state.session.revision;
    if (entityId === kMasterId) return this.state.master.revision;
    if (entityId === kRoutingId) return this.routing.info().revision;
    if (entityId === kExternalOutputId) return this.externalOutput.info().revision;
    if (entityId === kPluginsId) return this.plugins.revision();
    if (entityId === kRecorderId) return this.media.recorder().revision;
    if (entityId === kMediaPlayerId) return this.media.player().revision;
    const video = this.video.revisionOf(entityId);
    if (video !== undefined) return video;
    return (
      this.state.channels.find((c) => c.entity_id === entityId)?.revision ??
      this.state.pending.find((p) => p.entity_id === entityId)?.revision ??
      this.routing.level(entityId)?.revision
    );
  }

  private applyExternalOutput(
    command: Extract<
      DiscreteCommand,
      {
        type:
          | "set_external_output_config"
          | "set_external_output_key"
          | "set_external_output_running"
          | "test_external_output";
      }
    >,
  ): void {
    if (command.entity_id !== kExternalOutputId) return this.reject(command, "INVALID_STATE");
    const output = this.externalOutput;
    const before = output.info();
    const change = (() => {
      switch (command.type) {
        case "set_external_output_config":
          return output.setConfig(
            command.config,
            this.isExternalOutputSource(command.config.source_id),
          );
        case "set_external_output_key":
          return output.setKey(command.key);
        case "set_external_output_running":
          return output.setRunning(
            command.running,
            this.isExternalOutputSource(before.config.source_id),
          );
        case "test_external_output":
          return output.startTest();
      }
    })();
    if (!change.ok) return this.reject(command, change.error);
    this.ack(command, change.revision);
    const after = output.info();
    if (after === before) return;
    this.emitExternalOutput();
    if (
      command.type === "set_external_output_running" &&
      after.state === "STOPPED" &&
      command.running
    ) {
      this.emit({
        type: "notice",
        severity: "warning",
        code: "external_output_failed",
        params: {},
      });
    }
    if (after.state === "TESTING") {
      this.later(() => {
        if (output.finishTest()) this.emitExternalOutput();
      }, kFakeExternalOutputTestMs);
    }
  }

  private applyMedia(
    command: Extract<
      DiscreteCommand,
      {
        type:
          | "set_recorder_config"
          | "set_recording"
          | "load_media"
          | "set_media_transport"
          | "seek_media"
          | "set_media_target"
          | "refresh_media_library";
      }
    >,
  ): void {
    const isRecorderCommand =
      command.type === "set_recorder_config" || command.type === "set_recording";
    if (command.entity_id !== (isRecorderCommand ? kRecorderId : kMediaPlayerId)) {
      return this.reject(command, "INVALID_STATE");
    }
    const media = this.media;
    const change = (() => {
      switch (command.type) {
        case "set_recorder_config":
          return media.setConfig(command.config, (id) => this.isRecordingSource(id));
        case "set_recording": {
          const diskFull = command.recording && this.nextRecordingDiskFull;
          if (diskFull) this.nextRecordingDiskFull = false;
          return media.setRecording(command.recording, (id) => this.labelOf(id), diskFull);
        }
        case "load_media":
          return media.load(command.path);
        case "set_media_transport":
          return media.setTransport(command.transport, this.isMediaTarget(media.player().target));
        case "seek_media":
          return media.seek(command.position_ms);
        case "set_media_target":
          return media.setTarget(command.target, (id) => this.isMediaTarget(id));
        case "refresh_media_library":
          return { ok: true as const, revision: media.player().revision };
      }
    })();
    if (!change.ok) return this.reject(command, change.error);
    this.ack(command, change.revision);
    if (isRecorderCommand) {
      this.emitRecorder();
      // 録り終えたテイクはライブラリに足される。
      if (command.type === "set_recording" && !command.recording) this.emitMediaLibrary();
    } else if (command.type === "refresh_media_library") {
      this.emitMediaLibrary();
    } else {
      this.emitMediaPlayer();
    }
  }

  /** 録る対象として使えるか。ストリップ、Master、適用中のルーティングのバス。 */
  private isRecordingSource(id: string): boolean {
    return this.isMediaTarget(id) || this.state.channels.some((c) => c.entity_id === id);
  }

  /** メディアプレイヤーの流す先として使えるか。Master か、適用中のルーティングのバス。 */
  private isMediaTarget(id: string): boolean {
    return id === kMasterId || this.routing.info().applied.buses.some((b) => b.entity_id === id);
  }

  /** 録音のファイル名に使う表示名。Master は "Master"、バスは名前、ストリップは参加者名。 */
  private labelOf(id: string): string {
    if (id === kMasterId) return "Master";
    const bus = this.routing.info().applied.buses.find((b) => b.entity_id === id);
    if (bus !== undefined) return bus.name || bus.entity_id;
    const strip = this.state.channels.find((c) => c.entity_id === id);
    return strip?.name || strip?.short_id || id;
  }

  /** ルーティングの適用やストリップの削除の後に、録音とプレイヤーを追従させる。 */
  private syncMediaWithRouting(): void {
    if (this.media.pruneSources((id) => this.isRecordingSource(id))) this.emitRecorder();
    if (this.media.onRoutingApplied((id) => this.isMediaTarget(id))) {
      this.emitMediaPlayer();
      this.emit({
        type: "notice",
        severity: "warning",
        code: "media_player_target_removed",
        params: {},
      });
    }
  }

  private emitRecorder(): void {
    this.emit({ type: "recorder_updated", recorder: this.media.recorder() });
  }

  private emitMediaPlayer(): void {
    this.emit({ type: "media_player_updated", media_player: this.media.player() });
  }

  private emitMediaLibrary(): void {
    this.emit({ type: "media_library_updated", files: this.media.library() });
  }

  /** 外部出力で送り出せるか。Master か、適用中のルーティングのバス。 */
  private isExternalOutputSource(sourceId: string): boolean {
    if (sourceId === kMasterId) return true;
    return this.routing.info().applied.buses.some((b) => b.entity_id === sourceId);
  }

  /** 送り出していたバスがルーティングの適用でなくなったら、外部出力を止めて知らせる。 */
  private stopExternalOutputWithoutSource(): void {
    if (this.isExternalOutputSource(this.externalOutput.info().config.source_id)) return;
    if (!this.externalOutput.stopWithoutSource()) return;
    this.emitExternalOutput();
    this.emit({
      type: "notice",
      severity: "warning",
      code: "external_output_source_removed",
      params: {},
    });
  }

  private emitExternalOutput(): void {
    this.emit({ type: "external_output_updated", external_output: this.externalOutput.info() });
  }

  private stripIds(): string[] {
    return this.state.channels.map((c) => c.entity_id);
  }

  private emitRouting(): void {
    this.emit({ type: "routing_updated", routing: this.routing.info() });
  }

  /** 適用中の挿入と音源。どちらもプラグインを読み込む枠として同じ状態を持つ。 */
  private appliedInserts(): PluginSlot[] {
    const { applied } = this.routing.info();
    return [
      ...applied.inserts.map((i) => ({ ...i, instrument: false })),
      ...applied.instruments.map((i) => ({
        entity_id: i.entity_id,
        plugin_id: i.plugin_id,
        instrument: true,
      })),
    ];
  }

  private emitPlugins(): void {
    this.emit({ type: "plugins_updated", plugins: this.plugins.info(this.appliedInserts()) });
  }

  private emitPluginCatalog(): void {
    for (const page of this.plugins.pages()) this.emit(page);
  }

  private emitRouteLevel(level: RouteLevel): void {
    this.emit({ type: "route_level_updated", level });
  }

  /**
   * revision は、コマンドで変えられる値が変わったときだけ進める（bumpRevision = true）。
   * 観測値（接続状態、信号状態など）だけの変化では進めない（docs/adr/0015-control-protocol-messages.md）。
   */
  // 出力デバイスの選択。選んでも Master のミュートは変えない。開けなければ前のデバイスも閉じたまま。
  private selectOutput(command: DiscreteCommand, deviceId: string | null): void {
    if (command.entity_id !== kSessionId) return this.reject(command, "INVALID_STATE");
    const session = this.state.session;
    if (session.output_device_state === "OPEN" && session.output_device_id === deviceId) {
      this.ack(command, session.revision);
      return;
    }
    const device = session.output_devices.find((d) => d.id === deviceId);
    if (deviceId !== null && (device === undefined || device.id === "broken")) {
      this.updateSession({
        output_device_state: "NONE",
        output_device_name: null,
        output_device_id: null,
      });
      this.reject(command, "DEVICE_UNAVAILABLE");
      return;
    }
    const revision = this.updateSession(
      device === undefined
        ? { output_device_state: "NONE", output_device_name: null, output_device_id: null }
        : {
            output_device_state: "OPEN",
            output_device_name: device.name,
            output_device_id: device.id,
          },
    );
    this.ack(command, revision);
  }

  /** 招待を失効させ、少し遅れて新しい招待 URL を知らせる（pa-engine の登録待ちを模す）。 */
  private revokeInvite(command: DiscreteCommand): void {
    if (command.entity_id !== kSessionId) return this.reject(command, "INVALID_STATE");
    const state = this.state.session.state;
    if (state !== "READY" && state !== "ACTIVE") return this.reject(command, "INVALID_STATE");
    // 古い URL は登録が済むまで表示しない（エンジンと同じ）。
    this.ack(command, this.updateSession({ invite_url: null }));
    const next = kReissuedInviteUrls[this.reissuedInvites % kReissuedInviteUrls.length];
    this.reissuedInvites += 1;
    this.later(() => {
      // 登録の完了はエンジンの処理の進行なので revision を進めない。終了していれば捨てる。
      const now = this.state.session.state;
      if (now === "READY" || now === "ACTIVE") this.updateSession({ invite_url: next }, false);
    }, kCreateDelayMs);
  }

  private updateSession(patch: Partial<SessionInfo>, bumpRevision = true): number {
    const current = this.state.session;
    const session = { ...current, ...patch, revision: current.revision + (bumpRevision ? 1 : 0) };
    this.state = { ...this.state, session };
    this.emit({ type: "session_updated", session });
    return session.revision;
  }

  private updateMaster(patch: Partial<MasterStrip>, bumpRevision = true): number {
    const current = this.state.master;
    const master = { ...current, ...patch, revision: current.revision + (bumpRevision ? 1 : 0) };
    this.state = { ...this.state, master };
    this.emit({ type: "master_updated", master });
    return master.revision;
  }

  private updateChannel(
    entityId: string,
    patch: Partial<ChannelStrip>,
    bumpRevision = true,
  ): number {
    let revision = 0;
    const channels = this.state.channels.map((c) => {
      if (c.entity_id !== entityId) return c;
      const next = { ...c, ...patch, revision: c.revision + (bumpRevision ? 1 : 0) };
      revision = next.revision;
      this.emit({ type: "channel_updated", channel: next });
      return next;
    });
    this.state = { ...this.state, channels };
    return revision;
  }
}
