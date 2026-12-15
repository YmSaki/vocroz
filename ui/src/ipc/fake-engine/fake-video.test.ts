// SPDX-License-Identifier: AGPL-3.0-only
import { beforeEach, describe, expect, it } from "vitest";
import { FakeTimers } from "../../utils/fake-timers";
import type { EngineToUiMessage, VideoLayerGeometry } from "../messages";
import { FakeVideo, kFakeVideoId } from "./fake-video";

const kGeometry: VideoLayerGeometry = {
  x: 0.1,
  y: 0.1,
  width: 0.5,
  height: 0.5,
  crop_left: 0,
  crop_top: 0,
  crop_right: 0,
  crop_bottom: 0,
  opacity: 1,
};

let timers: FakeTimers;
let sent: EngineToUiMessage[];
let video: FakeVideo;

beforeEach(() => {
  timers = new FakeTimers();
  sent = [];
  video = new FakeVideo((m) => sent.push(m), timers);
});

describe("FakeVideo", () => {
  it("hello への応答で、外部出力、映像の全体、ソース、シーン、プロセスの状態の順に送る", () => {
    video.sendAll();
    const types = sent.map((m) => m.type);
    expect(types.slice(0, 3)).toEqual([
      "video_recorder_updated",
      "video_output_updated",
      "video_updated",
    ]);
    expect(types.at(-1)).toBe("video_process_updated");
    expect(types.filter((t) => t === "video_source_updated")).toHaveLength(3);
    expect(types.filter((t) => t === "video_scene_updated")).toHaveLength(2);
    // 映像のプロセスは必要になるまで起動しない。
    expect(video.processState()).toBe("STOPPED");
  });

  it("ソースを追加すると映像の revision を進め、接頭辞のない ID と欠けた設定は拒否する", () => {
    const before = video.video().revision;
    const config = {
      name: "カメラ",
      kind: "STILL_IMAGE" as const,
      window_executable: "",
      window_title: "",
      display_device: "",
      capture_cursor: false,
      path: "images/a.png",
    };
    expect(
      video.apply({
        type: "add_video_source",
        request_id: "pv.1",
        entity_id: kFakeVideoId,
        expected_revision: before,
        source_id: "src-new",
        config,
      }),
    ).toEqual({ ok: true, revision: before + 1 });
    expect(video.video().source_ids).toContain("src-new");
    expect(
      video.apply({
        type: "add_video_source",
        request_id: "pv.2",
        entity_id: kFakeVideoId,
        expected_revision: before + 1,
        source_id: "camera",
        config,
      }),
    ).toEqual({ ok: false, error: "INVALID_STATE" });
    expect(
      video.apply({
        type: "add_video_source",
        request_id: "pv.3",
        entity_id: kFakeVideoId,
        expected_revision: before + 1,
        source_id: "src-other",
        config: { ...config, path: "../a.png" },
      }),
    ).toEqual({ ok: false, error: "INVALID_STATE" });
  });

  it("ソースを削除すると、そのソースのレイヤーをすべてのシーンから取り除く", () => {
    video.apply({
      type: "remove_video_source",
      request_id: "pv.1",
      entity_id: "src-display",
      expected_revision: 1,
    });
    const layers = [video.scene("scene-main"), video.scene("scene-slides")].flatMap(
      (s) => s?.config.layers ?? [],
    );
    expect(layers.some((l) => l.source_id === "src-display")).toBe(false);
    expect(sent).toContainEqual({ type: "video_source_removed", entity_id: "src-display" });
  });

  it("番組に出ているシーンは削除できない", () => {
    expect(
      video.apply({
        type: "remove_video_scene",
        request_id: "pv.1",
        entity_id: "scene-main",
        expected_revision: 1,
      }),
    ).toEqual({ ok: false, error: "INVALID_STATE" });
  });

  it("番組を切り替えると映像のプロセスを起動し、少し後にソースを見つける", () => {
    video.apply({
      type: "set_program_scene",
      request_id: "pv.1",
      entity_id: kFakeVideoId,
      expected_revision: video.video().revision,
      scene_id: "scene-slides",
    });
    expect(video.video().program_scene_id).toBe("scene-slides");
    expect(video.processState()).toBe("STARTING");
    timers.advance(300);
    expect(video.processState()).toBe("RUNNING");
    expect(video.source("src-slides")?.status).toBe("ACTIVE");
  });

  it("プレビューは購読して映像のプロセスが動いているときだけ送る", async () => {
    video.tick(100);
    expect(sent.some((m) => m.type === "video_preview")).toBe(false);
    video.apply({
      type: "set_video_preview",
      request_id: "pv.1",
      entity_id: kFakeVideoId,
      expected_revision: video.video().revision,
      enabled: true,
    });
    timers.advance(300);
    video.tick(100);
    await Promise.resolve();
    await Promise.resolve();
    expect(sent.some((m) => m.type === "video_preview")).toBe(true);

    sent.length = 0;
    video.apply({
      type: "set_video_preview",
      request_id: "pv.2",
      entity_id: kFakeVideoId,
      expected_revision: video.video().revision,
      enabled: false,
    });
    video.tick(100);
    await Promise.resolve();
    await Promise.resolve();
    expect(sent.some((m) => m.type === "video_preview")).toBe(false);
  });

  it("レイヤーのドラッグは revision を進めずに適用し、古い seq と規則に合わない配置は捨てる", () => {
    const before = video.scene("scene-main")?.revision;
    const drag = (seq: number, geometry: VideoLayerGeometry) =>
      video.setLayerGeometry(
        {
          type: "set_video_layer_geometry",
          entity_id: "layer-main-logo",
          seq,
          geometry,
          origin: "pv-a",
        },
        true,
      );
    drag(2, kGeometry);
    drag(1, { ...kGeometry, x: 0.3 });
    drag(3, { ...kGeometry, width: 0 });
    const layer = video
      .scene("scene-main")
      ?.config.layers.find((l) => l.layer_id === "layer-main-logo");
    expect(layer?.geometry).toEqual(kGeometry);
    expect(video.scene("scene-main")?.revision).toBe(before);
    const acks = sent.filter((m) => m.type === "video_layer_geometry_ack");
    expect(acks).toEqual([
      {
        type: "video_layer_geometry_ack",
        entity_id: "layer-main-logo",
        seq: 2,
        applied_revision: before,
        origin: "pv-a",
      },
    ]);
  });

  it("FAILED の映像のプロセスを再起動する", () => {
    video.simulateProcessFailed();
    expect(sent).toContainEqual({
      type: "notice",
      severity: "warning",
      code: "video_process_failed",
      params: {},
    });
    const revision = video.video().revision;
    expect(
      video.apply({
        type: "restart_video_process",
        request_id: "pv.1",
        entity_id: kFakeVideoId,
        expected_revision: revision,
      }),
    ).toEqual({ ok: true, revision });
    timers.advance(300);
    expect(video.processState()).toBe("RUNNING");
  });
});
