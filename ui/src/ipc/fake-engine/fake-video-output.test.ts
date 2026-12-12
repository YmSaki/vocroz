// SPDX-License-Identifier: AGPL-3.0-only
import { beforeEach, describe, expect, it } from "vitest";
import { FakeTimers } from "../../utils/fake-timers";
import type { EngineToUiMessage, VideoOutputConfig } from "../messages";
import { FakeVideo, kFakeVideoId } from "./fake-video";
import {
  type VideoOutputCommand,
  isValidPassphrase,
  kFakeVideoOutputConnectMs,
  kFakeVideoOutputId,
} from "./fake-video-output";

const kPassphrase = "correct horse battery";

function config(overrides: Partial<VideoOutputConfig> = {}): VideoOutputConfig {
  return {
    host: "192.0.2.10",
    port: 9000,
    latency_ms: 120,
    key_length: "AES_128",
    stream_id: "",
    ...overrides,
  };
}

let timers: FakeTimers;
let sent: EngineToUiMessage[];
let video: FakeVideo;
let serial = 0;

/** コマンドから、テストごとに埋める項目を除いた形（union の各型ごとに除く）。 */
type Body<C> = C extends unknown
  ? Omit<C, "request_id" | "entity_id" | "expected_revision">
  : never;

function apply(command: Body<VideoOutputCommand>) {
  serial += 1;
  return video.output.apply({
    ...command,
    request_id: `vo.${serial}`,
    entity_id: kFakeVideoOutputId,
    expected_revision: video.output.info().revision,
  } as VideoOutputCommand);
}

function notices(): string[] {
  return sent.flatMap((m) => (m.type === "notice" ? [m.code] : []));
}

beforeEach(() => {
  timers = new FakeTimers();
  sent = [];
  video = new FakeVideo((m) => sent.push(m), timers);
});

describe("FakeVideoOutput", () => {
  it("停止し、宛先も passphrase もない状態で始める", () => {
    expect(video.output.info()).toMatchObject({
      state: "STOPPED",
      passphrase_configured: false,
      last_result: null,
    });
    expect(video.output.info().config.host).toBe("");
  });

  it("宛先か passphrase がなければ送信も接続テストも始めない（平文では送らない）", () => {
    expect(apply({ type: "set_video_output_running", running: true })).toEqual({
      ok: false,
      error: "INVALID_STATE",
    });
    expect(apply({ type: "set_video_output_config", config: config() }).ok).toBe(true);
    expect(apply({ type: "test_video_output" })).toEqual({ ok: false, error: "INVALID_STATE" });
    expect(apply({ type: "set_video_output_passphrase", passphrase: "short" }).ok).toBe(false);
    expect(apply({ type: "set_video_output_passphrase", passphrase: kPassphrase }).ok).toBe(true);
    expect(video.output.info().passphrase_configured).toBe(true);
  });

  it("開始すると映像のプロセスを起動し、接続中を経て送信中になる。送信中はキャンバスを変えられない", () => {
    apply({ type: "set_video_output_config", config: config() });
    apply({ type: "set_video_output_passphrase", passphrase: kPassphrase });
    expect(apply({ type: "set_video_output_running", running: true }).ok).toBe(true);
    expect(video.output.info().state).toBe("CONNECTING");
    expect(video.processState()).toBe("STARTING");
    // 送信中は設定を変えられない。
    expect(apply({ type: "set_video_output_config", config: config({ port: 9001 }) }).ok).toBe(
      false,
    );
    timers.advance(kFakeVideoOutputConnectMs);
    expect(video.output.info()).toMatchObject({ state: "RUNNING", last_result: "OK" });
    expect(
      video.apply({
        type: "set_video_canvas",
        request_id: "pv.1",
        entity_id: kFakeVideoId,
        expected_revision: video.video().revision,
        canvas: { width: 1280, height: 720, fps: 30 },
      }),
    ).toEqual({ ok: false, error: "INVALID_STATE" });
    expect(apply({ type: "set_video_output_running", running: false }).ok).toBe(true);
    expect(video.output.info().state).toBe("STOPPED");
  });

  it("名前を解決できない宛先と、断られる宛先は失敗の結果と通知を出して止まる", () => {
    apply({ type: "set_video_output_config", config: config({ host: "nowhere.invalid" }) });
    apply({ type: "set_video_output_passphrase", passphrase: kPassphrase });
    apply({ type: "set_video_output_running", running: true });
    timers.advance(kFakeVideoOutputConnectMs);
    expect(video.output.info()).toMatchObject({ state: "STOPPED", last_result: "RESOLVE_FAILED" });
    apply({ type: "set_video_output_config", config: config({ host: "obs.reject" }) });
    apply({ type: "test_video_output" });
    expect(video.output.info().state).toBe("TESTING");
    timers.advance(kFakeVideoOutputConnectMs);
    expect(video.output.info()).toMatchObject({ state: "STOPPED", last_result: "REJECTED" });
    expect(notices()).toEqual(["video_output_resolve_failed", "video_output_rejected"]);
  });

  it("接続テストに成功すると、止まったまま OK と成功の通知を出す", () => {
    apply({ type: "set_video_output_config", config: config() });
    apply({ type: "set_video_output_passphrase", passphrase: kPassphrase });
    apply({ type: "test_video_output" });
    timers.advance(kFakeVideoOutputConnectMs);
    expect(video.output.info()).toMatchObject({ state: "STOPPED", last_result: "OK" });
    expect(notices()).toEqual(["video_output_test_succeeded"]);
  });

  it("止めた後に届く古い接続の結果は当てはめない", () => {
    apply({ type: "set_video_output_config", config: config({ host: "nowhere.invalid" }) });
    apply({ type: "set_video_output_passphrase", passphrase: kPassphrase });
    apply({ type: "set_video_output_running", running: true });
    apply({ type: "set_video_output_running", running: false });
    timers.advance(kFakeVideoOutputConnectMs);
    expect(video.output.info()).toMatchObject({ state: "STOPPED", last_result: null });
    expect(notices()).toEqual([]);
  });

  it("映像のプロセスが落ちると、送信を PROCESS_FAILED で止める", () => {
    apply({ type: "set_video_output_config", config: config() });
    apply({ type: "set_video_output_passphrase", passphrase: kPassphrase });
    apply({ type: "set_video_output_running", running: true });
    timers.advance(kFakeVideoOutputConnectMs);
    video.simulateProcessFailed();
    expect(video.output.info()).toMatchObject({ state: "STOPPED", last_result: "PROCESS_FAILED" });
    expect(notices()).toContain("video_output_process_failed");
    // 自動の再起動を使い切った映像のプロセスでは始めず、PROCESS_FAILED を返す。
    expect(apply({ type: "set_video_output_running", running: true }).ok).toBe(true);
    expect(video.output.info()).toMatchObject({ state: "STOPPED", last_result: "PROCESS_FAILED" });
  });

  it("passphrase は 10 から 79 文字で、制御文字を含まない", () => {
    expect(isValidPassphrase("a".repeat(9))).toBe(false);
    expect(isValidPassphrase("a".repeat(10))).toBe(true);
    expect(isValidPassphrase("a".repeat(79))).toBe(true);
    expect(isValidPassphrase("a".repeat(80))).toBe(false);
    expect(isValidPassphrase("abcdefghij\n")).toBe(false);
  });
});
