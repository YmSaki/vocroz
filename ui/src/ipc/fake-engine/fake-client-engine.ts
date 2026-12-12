// SPDX-License-Identifier: AGPL-3.0-only
// 子機モードのフェイクエンジン。子機ロジック（session、transport、capture）の代わりに、
// 子機の画面の操作を受けて状態を返す。
//
// 招待に次の語を含めると、失敗の流れを確かめられる。
// - "expired": 招待の期限切れ（INVITE_EXPIRED）
// - "reject": 親機が参加を拒否（REJECTED）
// - "unreachable": NAT 越えの不成立（UNREACHABLE）
// - "mismatch": 解決した親機の公開鍵が招待の指紋と一致しない（HOST_KEY_MISMATCH）
//
// 接続すると、親機のオペレーターが少し後に返送を ON にしたものとして return_muted を外す。

import type {
  ClientSnapshot,
  ClientState,
  DiscreteCommand,
  ErrorCode,
  UiToEngineMessage,
} from "../messages";
import { FakeEngineBase, type FakeEngineOptions } from "./fake-engine-base";
import { FakeDiagnostics } from "./fake-diagnostics";
import { FakeUpdate } from "./fake-update";

const kClientId = "client";
/** 招待の解決から接続までの各段階の待ち時間（ms）。画面で遷移を目で追える長さにする。 */
const kStepDelayMs = 500;
/** 親機の承認を待つ時間（ms）。 */
const kApprovalDelayMs = 2500;

function initialSnapshot(): ClientSnapshot {
  return {
    entity_id: kClientId,
    revision: 1,
    client_state: "DISCONNECTED",
    failure_code: null,
    session_name: null,
    input_devices: [
      { id: "{0.0.1.00000000}.{mic-usb}", name: "マイク (USB Audio Interface)" },
      { id: "{0.0.1.00000000}.{line-realtek}", name: "ライン入力 (Realtek Audio)" },
    ],
    selected_input_id: null,
    input_missing: false,
    // 起動時は必ず送信ミュートから始める。
    send_muted: true,
    send_level_db: 0,
    return_muted: true,
    input_channels: 1,
    // アプリ音声は既定で送らない。
    app_audio: false,
    output_devices: [
      { id: "{0.0.0.00000000}.{phones-usb}", name: "ヘッドホン (USB Audio Interface)" },
      { id: "{0.0.0.00000000}.{speaker-realtek}", name: "スピーカー (Realtek Audio)" },
    ],
    // 返送は出演者が出力デバイスを選んだときだけ鳴らす。
    selected_output_id: null,
    output_missing: false,
    midi_inputs: [{ id: "midi-in:keyboard-usb", name: "USB MIDI Keyboard" }],
    // MIDI は出演者が機器を選んだときだけ送る。送るかどうかは送信ミュートに従う。
    selected_midi_input_id: null,
    midi_input_missing: false,
  };
}

/** 子機モードのフェイクエンジン。 */
export class FakeClientEngine extends FakeEngineBase {
  private state: ClientSnapshot = initialSnapshot();
  /** 接続の試行の世代。取り消しや再試行のあとに、古い試行の遷移を適用しないために使う。 */
  private attempt = 0;
  /** 更新の確認と適用（本物では remote-pa が受け持つ）。 */
  readonly updates: FakeUpdate;
  /** 診断レポートの作成（本物では remote-pa が受け持つ）。 */
  readonly diagnostics: FakeDiagnostics;

  constructor(options: FakeEngineOptions = {}) {
    super(options);
    this.updates = new FakeUpdate(this.timers, (message) => this.emit(message), null);
    this.diagnostics = new FakeDiagnostics(this.timers, (message) => this.emit(message));
  }

  /** 現在の状態（テストでの確認用）。 */
  snapshot(): ClientSnapshot {
    return this.state;
  }

  /** 選択中のマイクの抜去を再現する。送信ミュートの状態は変えない。 */
  simulateInputMissing(): void {
    // 入力の欠落は観測値なので revision を進めない（その最中の送信ミュートを衝突させないため）。
    this.update({ input_missing: true }, false);
    this.emit({ type: "notice", severity: "warning", code: "input_missing", params: {} });
  }

  /** 選択中の返送の出力デバイスの抜去を再現する。選択は残し、別のデバイスへは切り替えない。 */
  simulateOutputMissing(): void {
    if (this.state.selected_output_id === null) return;
    const lost = this.state.selected_output_id;
    this.update(
      {
        output_missing: true,
        output_devices: this.state.output_devices.filter((device) => device.id !== lost),
      },
      false,
    );
    this.emit({ type: "notice", severity: "warning", code: "return_output_lost", params: {} });
  }

  /** 選択中の MIDI 機器の抜去を再現する。選択は残し、別の機器へは切り替えない。 */
  simulateMidiInputMissing(): void {
    if (this.state.selected_midi_input_id === null) return;
    const lost = this.state.selected_midi_input_id;
    this.update(
      {
        midi_input_missing: true,
        midi_inputs: this.state.midi_inputs.filter((device) => device.id !== lost),
      },
      false,
    );
    this.emit({ type: "notice", severity: "warning", code: "midi_input_lost", params: {} });
  }

  /** 2 つ目の起動（招待 URL を開き直したなど）から招待が渡されたことを再現する。 */
  simulateInviteReceived(invite: string): void {
    this.emit({ type: "invite_received", invite });
  }

  /** 回線の途絶と再接続を再現する。 */
  simulateReconnect(): void {
    if (this.state.client_state !== "CONNECTED") return;
    this.update({ client_state: "RECONNECTING" }, false);
    const attempt = this.attempt;
    this.later(() => {
      if (attempt === this.attempt) this.update({ client_state: "CONNECTED" }, false);
    }, kApprovalDelayMs);
  }

  protected receive(message: UiToEngineMessage): void {
    switch (message.type) {
      case "hello":
        this.emit({ type: "client_snapshot", snapshot: this.state });
        this.emit({ type: "update_updated", update: this.updates.info() });
        this.emit({ type: "diagnostics_updated", diagnostics: this.diagnostics.info() });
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
        // 子機は、未接続か失敗のときだけ本番中ではない。
        const busy =
          this.state.client_state !== "DISCONNECTED" && this.state.client_state !== "FAILED";
        const change = this.updates.apply(message, busy);
        if (!change.ok) return this.reject(message, change.error);
        this.ack(message, change.revision);
        this.emit({ type: "update_updated", update: this.updates.info() });
        return;
      }
      case "set_gain":
        if (message.entity_id !== kClientId) return;
        // 連続値は seq の後勝ちで、revision を進めない（離散操作の expected_revision と衝突させないため）。
        this.update({ send_level_db: message.gain_db ?? -60 }, false);
        if (this.dropAcks) return;
        this.emit({
          type: "gain_ack",
          entity_id: kClientId,
          seq: message.seq,
          applied_revision: this.state.revision,
          origin: message.origin,
        });
        return;
      case "join":
      case "leave":
      case "select_input":
      case "set_send_mute":
      case "set_input_channels":
      case "set_app_audio":
      case "select_output":
      case "select_midi_input":
      case "set_return_mute":
      case "create_session":
      case "end_session":
      case "set_channel_mute":
      case "set_master_mute":
      case "stage_routing":
      case "commit_routing":
      case "discard_routing":
      case "set_route_mute":
      case "set_latency_target":
      case "approve_participant":
      case "reject_participant":
      case "remove_strip":
        this.applyCommand(message);
        return;
    }
  }

  protected meterLevels(): Record<string, number | null> {
    // 入力レベルは送信ミュート中も表示し、参加する前にマイクを確かめられるようにする。
    const hasInput = this.state.selected_input_id !== null && !this.state.input_missing;
    return { [kClientId]: hasInput ? this.signalLevel(-24) : null };
  }

  private applyCommand(command: DiscreteCommand): void {
    if (command.entity_id !== kClientId) return this.reject(command, "NOT_FOUND");
    if (command.expected_revision !== this.state.revision) {
      return this.reject(command, "REVISION_CONFLICT");
    }
    switch (command.type) {
      case "join":
        if (this.state.client_state !== "DISCONNECTED" && this.state.client_state !== "FAILED") {
          return this.reject(command, "INVALID_STATE");
        }
        this.ack(command, this.update({ client_state: "RESOLVING", failure_code: null }));
        this.runJoin(command.invite);
        return;
      case "leave":
        this.attempt++;
        this.ack(
          command,
          this.update({
            client_state: "DISCONNECTED",
            failure_code: null,
            session_name: null,
            return_muted: true,
          }),
        );
        return;
      case "select_input":
        // マイクを選んでも送信は始めない（send_muted はそのまま）。
        this.ack(
          command,
          this.update({ selected_input_id: command.device_id, input_missing: false }),
        );
        return;
      case "set_send_mute":
        this.ack(command, this.update({ send_muted: command.muted }));
        return;
      case "set_input_channels":
        this.ack(command, this.update({ input_channels: command.channels }));
        return;
      case "set_app_audio":
        this.ack(command, this.update({ app_audio: command.enabled }));
        return;
      case "select_output":
        // 出力を選んでも返送の ON と OFF は変わらない（親機が決める）。
        this.ack(
          command,
          this.update({ selected_output_id: command.device_id, output_missing: false }),
        );
        return;
      case "select_midi_input":
        // MIDI 機器を選んでも送信は始めない（send_muted はそのまま）。
        this.ack(
          command,
          this.update({
            selected_midi_input_id: command.device_id,
            midi_input_missing: false,
          }),
        );
        return;
      case "create_session":
      case "end_session":
      case "set_channel_mute":
      case "set_master_mute":
      case "stage_routing":
      case "commit_routing":
      case "discard_routing":
      case "set_route_mute":
      case "set_latency_target":
      case "set_return_mute":
      case "approve_participant":
      case "reject_participant":
      case "remove_strip":
        this.reject(command, "INVALID_STATE");
        return;
    }
  }

  /** 招待の解決から接続までを順に進める。 */
  private runJoin(invite: string): void {
    const attempt = ++this.attempt;
    const lower = invite.toLowerCase();
    const failWith = (code: ErrorCode) =>
      this.update({ client_state: "FAILED", failure_code: code }, false);
    const steps: { state: ClientState; delayMs: number; failure?: ErrorCode }[] = [
      { state: "AUTHENTICATING", delayMs: kStepDelayMs },
      { state: "WAITING_APPROVAL", delayMs: kStepDelayMs },
      { state: "CONNECTING", delayMs: kApprovalDelayMs },
      { state: "CONNECTED", delayMs: kStepDelayMs },
    ];
    if (lower.includes("expired"))
      steps.splice(0, steps.length, {
        state: "FAILED",
        delayMs: kStepDelayMs,
        failure: "INVITE_EXPIRED",
      });
    else if (lower.includes("mismatch"))
      steps.splice(0, steps.length, {
        state: "FAILED",
        delayMs: kStepDelayMs,
        failure: "HOST_KEY_MISMATCH",
      });
    else if (lower.includes("reject"))
      steps.splice(2, 2, { state: "FAILED", delayMs: kApprovalDelayMs, failure: "REJECTED" });
    else if (lower.includes("unreachable"))
      steps.splice(3, 1, { state: "FAILED", delayMs: kStepDelayMs, failure: "UNREACHABLE" });

    const run = (index: number) => {
      const step = steps[index];
      if (step === undefined) return;
      this.later(() => {
        if (attempt !== this.attempt) return;
        if (step.failure !== undefined) {
          failWith(step.failure);
          return;
        }
        // 接続の進行は観測値なので revision を進めない。進めると、接続処理の途中の送信ミュートが
        // REVISION_CONFLICT になる（docs/adr/0015-control-protocol-messages.md）。
        this.update(
          {
            client_state: step.state,
            session_name: step.state === "RESOLVING" ? null : "日曜リハーサル",
          },
          false,
        );
        if (step.state === "CONNECTED") {
          // 返送の ON と OFF は親機が決める観測値なので、revision を進めない。
          this.later(() => {
            if (attempt === this.attempt) this.update({ return_muted: false }, false);
          }, kApprovalDelayMs);
        }
        run(index + 1);
      }, step.delayMs);
    };
    run(0);
  }

  private update(patch: Partial<ClientSnapshot>, bumpRevision = true): number {
    this.state = {
      ...this.state,
      ...patch,
      revision: this.state.revision + (bumpRevision ? 1 : 0),
    };
    this.emit({ type: "client_updated", client: this.state });
    return this.state.revision;
  }
}
