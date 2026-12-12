// SPDX-License-Identifier: AGPL-3.0-only
// フェイクエンジンの映像の外部出力（SRT）。pa-engine の session（VideoOutputDesk）と映像のプロセスの
// 送信を簡略化して、設定、passphrase、開始と停止、接続テストと、その結果の通知を再現する。
// 規則の正本は C++ 側（modules/session/src/video_output_desk.cpp、docs/adr/0046-video-architecture.md）で、
// ここは画面の開発と手動の確認のための写しである。passphrase は長さと文字を確かめて「設定済み」にする
// だけで、中身は持たない（エンジンも UI へ返さない）。

import { kBrowserTimers, type Timers } from "../../utils/timers";
import type {
  DiscreteCommand,
  EngineToUiMessage,
  ErrorCode,
  VideoOutput,
  VideoOutputConfig,
  VideoOutputResult,
} from "../messages";

/** 映像の外部出力の entity。 */
export const kFakeVideoOutputId = "video_output";
/** 接続か接続テストの結果が出るまでの時間（ms）。接続中の表示を画面で確かめられる長さにする。 */
export const kFakeVideoOutputConnectMs = 800;
/** 値の範囲。control-protocol の定数と同じ値。 */
const kMaxHostLength = 253;
const kMinLatencyMs = 20;
const kMaxLatencyMs = 8000;
const kMaxStreamIdLength = 512;
const kMinPassphraseLength = 10;
const kMaxPassphraseLength = 79;
/**
 * 名前を解決できない宛先として扱う接尾辞（RFC 6761 の .invalid）と、受信側に断られる宛先として扱う接尾辞。
 * 画面で失敗の表示を再現できるようにする。
 */
const kUnresolvableSuffix = ".invalid";
const kRejectingSuffix = ".reject";

/** 映像の外部出力のコマンド。 */
export type VideoOutputCommand = Extract<
  DiscreteCommand,
  {
    type:
      | "set_video_output_config"
      | "set_video_output_passphrase"
      | "set_video_output_running"
      | "test_video_output";
  }
>;

/** 映像の外部出力のコマンドか。 */
export function isVideoOutputCommand(command: DiscreteCommand): command is VideoOutputCommand {
  switch (command.type) {
    case "set_video_output_config":
    case "set_video_output_passphrase":
    case "set_video_output_running":
    case "test_video_output":
      return true;
    default:
      return false;
  }
}

/** コマンドの適用の結果。 */
export type VideoOutputChange = { ok: true; revision: number } | { ok: false; error: ErrorCode };

/** 映像のプロセスへの依頼。フェイクの映像（FakeVideo）が受け持つ。 */
export interface FakeVideoProcess {
  /** 止まっていれば起動し、起動中か動いていれば true。 */
  ensureStarted(): boolean;
}

// 制御文字（C0 と DEL）。libsrt と受信側の表示を乱さないよう、エンジンは受け付けない。
function hasControl(text: string): boolean {
  // eslint-disable-next-line no-control-regex
  return /[\u0000-\u001f\u007f]/.test(text);
}

/** passphrase として受け付けられるか。video の is_valid_stream_passphrase() の写し。 */
export function isValidPassphrase(text: string): boolean {
  return (
    text.length >= kMinPassphraseLength && text.length <= kMaxPassphraseLength && !hasControl(text)
  );
}

function isValidConfig(config: VideoOutputConfig): boolean {
  return (
    config.host.length <= kMaxHostLength &&
    !hasControl(config.host) &&
    Number.isInteger(config.port) &&
    config.port >= 1 &&
    config.port <= 65535 &&
    Number.isInteger(config.latency_ms) &&
    config.latency_ms >= kMinLatencyMs &&
    config.latency_ms <= kMaxLatencyMs &&
    config.stream_id.length <= kMaxStreamIdLength &&
    !hasControl(config.stream_id)
  );
}

/** 結果ごとの通知の種別。VideoOutputDesk の notice_code_of() の写し。 */
function noticeCodeOf(result: VideoOutputResult): string {
  switch (result) {
    case "RESOLVE_FAILED":
      return "video_output_resolve_failed";
    case "CONNECT_FAILED":
      return "video_output_connect_failed";
    case "REJECTED":
      return "video_output_rejected";
    case "CONNECTION_LOST":
      return "video_output_connection_lost";
    case "ENCODER_UNAVAILABLE":
      return "video_output_encoder_unavailable";
    case "PROCESS_FAILED":
      return "video_output_process_failed";
    case "OK":
    case "ENCODE_FAILED":
    case "DEVICE_LOST":
      return "video_output_failed";
  }
}

/** フェイクエンジンの映像の外部出力。 */
export class FakeVideoOutput {
  private state: VideoOutput = {
    entity_id: kFakeVideoOutputId,
    revision: 1,
    config: { host: "", port: 9000, latency_ms: 120, key_length: "AES_128", stream_id: "" },
    passphrase_configured: false,
    // 起動時は停止から始める（初期ミュートと同じ考え方）。
    state: "STOPPED",
    last_result: null,
  };
  /** 今の開始か接続テストの番号。止めた後に古い結果を当てはめないために使う。 */
  private attempt = 0;

  /**
   * @param emit UI へのメッセージの送り先
   * @param process 映像のプロセス
   * @param timers タイマー（接続の遅れ）
   */
  constructor(
    private readonly emit: (message: EngineToUiMessage) => void,
    private readonly process: FakeVideoProcess,
    private readonly timers: Timers = kBrowserTimers,
  ) {}

  /** 今の状態の写し。 */
  info(): VideoOutput {
    return { ...this.state, config: { ...this.state.config } };
  }

  /** 接続中か送信中か（キャンバスの変更を断るのに使う）。 */
  active(): boolean {
    return this.state.state === "CONNECTING" || this.state.state === "RUNNING";
  }

  /** 接続した UI へ今の状態を送る（hello の応答）。 */
  send(): void {
    this.emit({ type: "video_output_updated", output: this.info() });
  }

  /**
   * コマンドを適用する。revision の確かめは呼び出し側が済ませている。
   * @param command コマンド
   */
  apply(command: VideoOutputCommand): VideoOutputChange {
    switch (command.type) {
      case "set_video_output_config":
        return this.setConfig(command.config);
      case "set_video_output_passphrase":
        if (this.state.state !== "STOPPED" || !isValidPassphrase(command.passphrase)) {
          return { ok: false, error: "INVALID_STATE" };
        }
        this.update({ passphrase_configured: true, last_result: null });
        return this.done();
      case "set_video_output_running":
        return command.running ? this.start() : this.stop();
      case "test_video_output":
        return this.test();
    }
  }

  /** エンジンか映像のプロセスの再起動を再現する。送信は止めた状態から始める。 */
  restart(): void {
    this.attempt += 1;
    if (this.state.state !== "STOPPED") this.update({ state: "STOPPED" });
  }

  /** 映像のプロセスが止まったことを再現する。送信と接続テストを PROCESS_FAILED で止める。 */
  processFailed(): void {
    this.attempt += 1;
    if (this.state.state !== "STOPPED") this.finish("PROCESS_FAILED");
  }

  private setConfig(config: VideoOutputConfig): VideoOutputChange {
    if (this.state.state !== "STOPPED" || !isValidConfig(config)) {
      return { ok: false, error: "INVALID_STATE" };
    }
    if (JSON.stringify(config) !== JSON.stringify(this.state.config)) {
      // 宛先が変われば前の結果はもう当てはまらない。
      this.update({ config: { ...config }, last_result: null });
      return this.done();
    }
    return { ok: true, revision: this.state.revision };
  }

  private start(): VideoOutputChange {
    if (this.active()) return { ok: true, revision: this.state.revision };
    if (this.state.state === "TESTING" || !this.ready()) {
      // 宛先か passphrase がなければ始めない（平文では送らない）。
      return { ok: false, error: "INVALID_STATE" };
    }
    if (!this.process.ensureStarted()) {
      this.finish("PROCESS_FAILED");
      return { ok: true, revision: this.state.revision };
    }
    this.update({ state: "CONNECTING", last_result: null });
    const attempt = ++this.attempt;
    this.timers.setTimeout(() => {
      if (attempt !== this.attempt || this.state.state !== "CONNECTING") return;
      const result = this.connect();
      if (result === "OK") {
        this.update({ state: "RUNNING", last_result: "OK" });
        this.send();
      } else {
        this.finish(result);
      }
    }, kFakeVideoOutputConnectMs);
    return this.done();
  }

  private stop(): VideoOutputChange {
    if (this.active()) {
      this.attempt += 1;
      this.update({ state: "STOPPED" });
      this.send();
    }
    return { ok: true, revision: this.state.revision };
  }

  private test(): VideoOutputChange {
    if (this.state.state !== "STOPPED" || !this.ready()) {
      return { ok: false, error: "INVALID_STATE" };
    }
    if (!this.process.ensureStarted()) {
      this.finish("PROCESS_FAILED");
      return { ok: true, revision: this.state.revision };
    }
    this.update({ state: "TESTING", last_result: null });
    const attempt = ++this.attempt;
    this.timers.setTimeout(() => {
      if (attempt !== this.attempt || this.state.state !== "TESTING") return;
      const result = this.connect();
      if (result !== "OK") {
        this.finish(result);
        return;
      }
      this.update({ state: "STOPPED", last_result: "OK" });
      this.send();
      this.emit({
        type: "notice",
        severity: "info",
        code: "video_output_test_succeeded",
        params: {},
      });
    }, kFakeVideoOutputConnectMs);
    return this.done();
  }

  private ready(): boolean {
    return this.state.config.host !== "" && this.state.passphrase_configured;
  }

  private connect(): VideoOutputResult {
    const host = this.state.config.host;
    if (host.endsWith(kUnresolvableSuffix)) return "RESOLVE_FAILED";
    if (host.endsWith(kRejectingSuffix)) return "REJECTED";
    return "OK";
  }

  private finish(result: VideoOutputResult): void {
    this.update({ state: "STOPPED", last_result: result });
    this.send();
    this.emit({ type: "notice", severity: "warning", code: noticeCodeOf(result), params: {} });
  }

  /** 状態を変えて送り、今の revision を返す（コマンドの応答用）。 */
  private done(): VideoOutputChange {
    this.send();
    return { ok: true, revision: this.state.revision };
  }

  private update(patch: Partial<VideoOutput>): void {
    this.state = { ...this.state, ...patch, revision: this.state.revision + 1 };
  }
}
