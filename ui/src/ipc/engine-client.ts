// SPDX-License-Identifier: AGPL-3.0-only
// エンジンへのコマンドの送信を受け持つクライアント。
//
// 離散コマンド（ミュートなど）は request_id を付けて送り、ACK か拒否が届くまで待つ。
// 表示は ACK のあとにエンジンから届く状態で更新するので、ここでは結果を返すだけにする。
//
// 連続値（フェーダーなど）はドラッグ中に大量に発生するため、entity ごとに 60 Hz に間引いて送る。
// 送ってから 500 ms 以内に ACK が来なければ、エンジンに届いていないとみなして呼び出し側に知らせる。
// 呼び出し側は楽観的に更新した表示を元に戻し、警告を出す。
// 映像のレイヤーの配置のドラッグ（set_video_layer_geometry）も同じ規則で送り、
// video_layer_geometry_ack で適用を知る（docs/adr/0046-video-architecture.md）。
//
// request_id と seq はクライアントごとに 1 から数えるので、画面を開き直すと同じ番号をもう一度使う。
// エンジンは UI の再表示にまたがって動き続け、前の画面の request_id と seq を覚えているため、
// クライアントごとに新しい送り元の ID（origin）を振り、request_id の頭と set_gain に付ける
// （docs/adr/0044-ui-instance-namespace.md）。

import type {
  DiscreteCommandBody,
  EngineToUiMessage,
  ErrorCode,
  GainDb,
  UiToEngineMessage,
  VideoLayerGeometry,
} from "./messages";
import type { MessageListener, Transport } from "./transport";
import { kBrowserTimers, type Timers } from "../utils/timers";

/** 離散コマンドの結果。 */
export type CommandResult =
  { ok: true; applied_revision: number } | { ok: false; error_code: ErrorCode | "TIMEOUT" };

/** 連続値の送信の結果。settled はすべて適用済み、timeout は ACK が期限内に届かなかったことを表す。 */
export type ContinuousOutcome = "settled" | "timeout";

/** 連続値の送信の結果を受け取るリスナー。 */
export type ContinuousListener = (entityId: string, outcome: ContinuousOutcome) => void;

/**
 * 連続値を送る最小間隔（ms）。約 60 Hz。画面の更新周期より細かく送っても操作者には区別できないため。
 * 1000 / 60 だと時刻の加算の丸め誤差で間隔の判定がぶれるので、整数の 16 ms にする。
 */
export const kContinuousSendIntervalMs = 16;
/** 連続値の ACK を待つ時間（ms）。これを超えたら表示を戻して警告する。 */
export const kContinuousAckTimeoutMs = 500;
/**
 * 離散コマンドの ACK を待つ時間（ms）。
 * 操作の応答の目標（p95 で 100 ms）より十分長くし、通常の遅れでは警告しないようにする。
 */
export const kDiscreteAckTimeoutMs = 2000;

/** 送り元の ID のうち、クライアントごとにランダムに振る部分のバイト数。8 バイト（64 ビット）あれば、
 * 開き直した画面どうしで偶然に重なることは実際には起きない。 */
const kInstanceIdBytes = 8;

/**
 * クライアントのインスタンスを見分けるランダムな ID を作る。
 * 時刻から作ると、時計の巻き戻りで前の画面の ID と重なりうるので、乱数を使う。
 * @returns 16 進の文字列
 */
export function newInstanceId(): string {
  const bytes = new Uint8Array(kInstanceIdBytes);
  crypto.getRandomValues(bytes);
  return Array.from(bytes, (b) => b.toString(16).padStart(2, "0")).join("");
}

/** 連続値の種類ごとの値。種類で送るメッセージ（set_gain か set_video_layer_geometry）が決まる。 */
type ContinuousValue =
  { kind: "gain"; value: GainDb } | { kind: "geometry"; value: VideoLayerGeometry };

/** 連続値の種類。 */
type ContinuousKind = ContinuousValue["kind"];

/** entity ごとの連続値の送信状態。 */
interface ContinuousChannel {
  /** 値の種類。entity ごとに 1 つ（音量の entity とレイヤーの ID は重ならない）。 */
  kind: ContinuousKind;
  /** 次に送るシーケンス番号。 */
  nextSeq: number;
  /** 間引きのために送らずに保留している最新値。 */
  pendingValue: ContinuousValue | undefined;
  /** 最後に送った時刻。 */
  lastSentAt: number;
  /** 保留中の値を送るタイマー。 */
  flushTimer: unknown;
  /** ACK を待っている送信（シーケンス番号と送信時刻）。古い順。 */
  unacked: { seq: number; sentAt: number }[];
  /** 最も古い未 ACK の送信の期限のタイマー。 */
  timeoutTimer: unknown;
}

/** 離散コマンドの ACK 待ち。 */
interface PendingRequest {
  resolve: (result: CommandResult) => void;
  timer: unknown;
}

/** エンジンへのコマンドの送信と、ACK の待ち合わせを行うクライアント。 */
export class EngineClient {
  /** このクライアントが送る request_id の頭と set_gain の origin。 */
  readonly origin: string;
  private nextRequestId = 1;
  private readonly pending = new Map<string, PendingRequest>();
  private readonly continuous = new Map<string, ContinuousChannel>();
  private readonly continuousListeners: Record<ContinuousKind, Set<ContinuousListener>> = {
    gain: new Set(),
    geometry: new Set(),
  };

  /**
   * @param transport エンジンとの通信経路
   * @param timers タイマー（テストではフェイクを渡す）
   * @param requestPrefix request_id の接頭辞。1 本の接続を複数の窓で共有するときは、エンジンの応答が
   *   すべての窓に届くので、窓ごとに違う値にして自分の応答だけを受け取る（docs/adr/0038-routing-window.md）
   * @param instanceId このクライアントのインスタンスの ID（テストでは固定の値を渡す）
   */
  constructor(
    private readonly transport: Transport,
    private readonly timers: Timers = kBrowserTimers,
    requestPrefix = "r",
    instanceId: string = newInstanceId(),
  ) {
    this.origin = `${requestPrefix}-${instanceId}`;
    transport.subscribe((message) => this.handle(message));
  }

  /** エンジンに接続したことを知らせ、全状態のスナップショットを要求する。 */
  hello(): void {
    this.transport.send({ type: "hello" });
  }

  /**
   * エンジンからのメッセージを購読する。ACK も含めてすべてのメッセージが届く。
   * @returns 購読を解除する関数
   */
  subscribe(listener: MessageListener): () => void {
    return this.transport.subscribe(listener);
  }

  /**
   * 離散コマンドを送り、ACK か拒否を待つ。
   * @param entityId 操作する entity
   * @param expectedRevision UI が表示している entity の revision
   * @param body コマンドの本体
   * @returns 結果。期限内に応答がなければ TIMEOUT
   */
  sendCommand(
    entityId: string,
    expectedRevision: number,
    body: DiscreteCommandBody,
  ): Promise<CommandResult> {
    const requestId = `${this.origin}.${this.nextRequestId++}`;
    return new Promise((resolve) => {
      const timer = this.timers.setTimeout(() => {
        this.pending.delete(requestId);
        resolve({ ok: false, error_code: "TIMEOUT" });
      }, kDiscreteAckTimeoutMs);
      this.pending.set(requestId, { resolve, timer });
      const message: UiToEngineMessage = {
        ...body,
        request_id: requestId,
        entity_id: entityId,
        expected_revision: expectedRevision,
      };
      this.transport.send(message);
    });
  }

  /**
   * 連続値を送る。60 Hz より速く呼ばれた分は間引き、最新値だけを後で送る。
   * @param entityId 操作する entity
   * @param value 新しい値
   */
  setContinuous(entityId: string, value: GainDb): void {
    this.setContinuousValue(entityId, { kind: "gain", value });
  }

  /**
   * レイヤーの配置のドラッグを送る。setContinuous と同じく 60 Hz に間引き、最新値だけを後で送る。
   * 終わったら flush() で残りを送る。
   * @param layerId レイヤーの ID
   * @param geometry 新しい配置
   */
  setLayerGeometry(layerId: string, geometry: VideoLayerGeometry): void {
    this.setContinuousValue(layerId, { kind: "geometry", value: geometry });
  }

  private setContinuousValue(entityId: string, value: ContinuousValue): void {
    const channel = this.channelFor(entityId, value.kind);
    const elapsed = this.timers.now() - channel.lastSentAt;
    if (elapsed >= kContinuousSendIntervalMs && channel.flushTimer === undefined) {
      this.sendContinuousNow(entityId, channel, value);
      return;
    }
    channel.pendingValue = value;
    if (channel.flushTimer === undefined) {
      channel.flushTimer = this.timers.setTimeout(
        () => this.flush(entityId),
        Math.max(0, kContinuousSendIntervalMs - elapsed),
      );
    }
  }

  /**
   * 間引きで保留している値をすぐに送る。ドラッグの終了時に呼び、最後の値を確実に届ける。
   * @param entityId 操作した entity
   */
  flush(entityId: string): void {
    const channel = this.continuous.get(entityId);
    if (channel === undefined) return;
    if (channel.flushTimer !== undefined) {
      this.timers.clearTimeout(channel.flushTimer);
      channel.flushTimer = undefined;
    }
    if (channel.pendingValue !== undefined) {
      const value = channel.pendingValue;
      channel.pendingValue = undefined;
      this.sendContinuousNow(entityId, channel, value);
    }
  }

  /**
   * 連続値の送信の結果を購読する。
   * @returns 購読を解除する関数
   */
  onContinuousOutcome(listener: ContinuousListener): () => void {
    this.continuousListeners.gain.add(listener);
    return () => this.continuousListeners.gain.delete(listener);
  }

  /**
   * レイヤーの配置のドラッグの送信の結果を購読する。
   * @returns 購読を解除する関数
   */
  onLayerGeometryOutcome(listener: ContinuousListener): () => void {
    this.continuousListeners.geometry.add(listener);
    return () => this.continuousListeners.geometry.delete(listener);
  }

  private channelFor(entityId: string, kind: ContinuousKind): ContinuousChannel {
    let channel = this.continuous.get(entityId);
    if (channel === undefined) {
      channel = {
        kind,
        nextSeq: 1,
        pendingValue: undefined,
        lastSentAt: Number.NEGATIVE_INFINITY,
        flushTimer: undefined,
        unacked: [],
        timeoutTimer: undefined,
      };
      this.continuous.set(entityId, channel);
    }
    return channel;
  }

  private sendContinuousNow(
    entityId: string,
    channel: ContinuousChannel,
    value: ContinuousValue,
  ): void {
    const seq = channel.nextSeq++;
    const now = this.timers.now();
    channel.lastSentAt = now;
    channel.unacked.push({ seq, sentAt: now });
    if (channel.timeoutTimer === undefined) this.scheduleTimeout(entityId, channel);
    if (value.kind === "gain") {
      this.transport.send({
        type: "set_gain",
        entity_id: entityId,
        seq,
        gain_db: value.value,
        origin: this.origin,
      });
    } else {
      this.transport.send({
        type: "set_video_layer_geometry",
        entity_id: entityId,
        seq,
        geometry: value.value,
        origin: this.origin,
      });
    }
  }

  /** 最も古い未 ACK の送信の期限にタイマーを合わせる。 */
  private scheduleTimeout(entityId: string, channel: ContinuousChannel): void {
    if (channel.timeoutTimer !== undefined) {
      this.timers.clearTimeout(channel.timeoutTimer);
      channel.timeoutTimer = undefined;
    }
    const oldest = channel.unacked[0];
    if (oldest === undefined) return;
    const remaining = oldest.sentAt + kContinuousAckTimeoutMs - this.timers.now();
    channel.timeoutTimer = this.timers.setTimeout(
      () => this.expire(entityId),
      Math.max(0, remaining),
    );
  }

  private expire(entityId: string): void {
    const channel = this.continuous.get(entityId);
    if (channel === undefined) return;
    channel.timeoutTimer = undefined;
    // 期限切れの後に古い ACK が届いても、戻した表示を再び動かさないよう、待ちを捨てる。
    channel.unacked = [];
    if (channel.flushTimer !== undefined) {
      this.timers.clearTimeout(channel.flushTimer);
      channel.flushTimer = undefined;
    }
    channel.pendingValue = undefined;
    this.emitContinuous(entityId, channel.kind, "timeout");
  }

  private handle(message: EngineToUiMessage): void {
    switch (message.type) {
      case "ack":
        this.settle(message.request_id, { ok: true, applied_revision: message.applied_revision });
        return;
      case "reject":
        this.settle(message.request_id, { ok: false, error_code: message.error_code });
        return;
      case "gain_ack":
      case "video_layer_geometry_ack":
        // 接続を共有するほかの窓が送った値への応答は、このクライアントの seq とは関係がない。
        if (message.origin !== this.origin) return;
        this.acknowledgeContinuous(message.entity_id, message.seq);
        return;
      case "mixer_snapshot":
      case "client_snapshot":
      case "session_updated":
      case "channel_updated":
      case "channel_removed":
      case "master_updated":
      case "pending_updated":
      case "client_updated":
      case "routing_updated":
      case "route_level_updated":
      case "meters":
      case "link_stats":
      case "notice":
      case "invite_received":
      case "video_updated":
      case "video_source_updated":
      case "video_source_removed":
      case "video_scene_updated":
      case "video_scene_removed":
      case "video_process_updated":
      case "video_recorder_updated":
      case "video_output_updated":
      // プレビューは Production Editor の画面が直接購読して描く。
      case "video_preview":
      case "engine_lost":
      case "update_updated":
      case "diagnostics_updated":
        return;
    }
  }

  private settle(requestId: string, result: CommandResult): void {
    const request = this.pending.get(requestId);
    if (request === undefined) return;
    this.timers.clearTimeout(request.timer);
    this.pending.delete(requestId);
    request.resolve(result);
  }

  private acknowledgeContinuous(entityId: string, seq: number): void {
    const channel = this.continuous.get(entityId);
    if (channel === undefined || channel.unacked.length === 0) return;
    // ACK の seq 以下はすべて適用済み（後勝ちなので、それより古い値は上書きされている）。
    channel.unacked = channel.unacked.filter((entry) => entry.seq > seq);
    this.scheduleTimeout(entityId, channel);
    if (channel.unacked.length === 0 && channel.pendingValue === undefined) {
      this.emitContinuous(entityId, channel.kind, "settled");
    }
  }

  private emitContinuous(entityId: string, kind: ContinuousKind, outcome: ContinuousOutcome): void {
    for (const listener of this.continuousListeners[kind]) listener(entityId, outcome);
  }
}
