// SPDX-License-Identifier: AGPL-3.0-only
// 映像の状態のストアのテスト。届いた値をそのまま保持し、スナップショットとエンジンの喪失で捨てる。

import { describe, expect, it } from "vitest";
import { FakeMixerEngine } from "../ipc/fake-engine/fake-mixer-engine";
import type { VideoScene, VideoSource } from "../ipc/messages";
import { VideoStore } from "./video-store";

const source: VideoSource = {
  entity_id: "src-1",
  revision: 1,
  config: {
    name: "ロゴ",
    kind: "STILL_IMAGE",
    path: "logo.png",
    window_executable: "",
    window_title: "",
    display_device: "",
    capture_cursor: false,
  },
  status: "PENDING",
};

const scene: VideoScene = {
  entity_id: "scene-1",
  revision: 1,
  config: { name: "メイン", layers: [] },
};

describe("VideoStore", () => {
  it("映像の全体、ソース、シーン、プロセスの状態を取り込み、削除を反映する", () => {
    const store = new VideoStore();
    store.apply({
      type: "video_updated",
      video: {
        entity_id: "video",
        revision: 2,
        canvas: { width: 1920, height: 1080, fps: 30 },
        program_scene_id: null,
        source_ids: ["src-1"],
        scene_ids: ["scene-1"],
      },
    });
    store.apply({ type: "video_source_updated", source });
    store.apply({ type: "video_scene_updated", scene });
    store.apply({ type: "video_process_updated", state: "RUNNING" });
    expect(store.get().video?.revision).toBe(2);
    expect(store.get().sources.get("src-1")).toEqual(source);
    expect(store.get().scenes.get("scene-1")).toEqual(scene);
    expect(store.get().process).toBe("RUNNING");

    store.apply({ type: "video_source_updated", source: { ...source, status: "LOST" } });
    expect(store.get().sources.get("src-1")?.status).toBe("LOST");
    store.apply({ type: "video_source_removed", entity_id: "src-1" });
    store.apply({ type: "video_scene_removed", entity_id: "scene-1" });
    expect(store.get().sources.size).toBe(0);
    expect(store.get().scenes.size).toBe(0);
  });

  it("スナップショットとエンジンの喪失で前の値を捨てる（続いて全体が届き直す）", () => {
    const store = new VideoStore();
    store.apply({ type: "video_source_updated", source });
    store.apply({ type: "video_process_updated", state: "RUNNING" });
    store.apply({ type: "engine_lost" });
    expect(store.get().sources.size).toBe(0);
    expect(store.get().process).toBeNull();

    store.apply({ type: "video_source_updated", source });
    const snapshot = new FakeMixerEngine({ meterIntervalMs: 0 }).snapshot();
    store.apply({ type: "mixer_snapshot", snapshot });
    expect(store.get().sources.size).toBe(0);
  });

  it("映像の外部出力を取り込み、エンジンの喪失で捨てる", () => {
    const store = new VideoStore();
    const output = {
      entity_id: "video_output",
      revision: 3,
      config: {
        host: "192.0.2.10",
        port: 9000,
        latency_ms: 120,
        key_length: "AES_256" as const,
        stream_id: "",
      },
      passphrase_configured: true,
      state: "RUNNING" as const,
      last_result: "OK" as const,
    };
    store.apply({ type: "video_output_updated", output });
    expect(store.get().output).toEqual(output);
    store.apply({ type: "engine_lost" });
    expect(store.get().output).toBeNull();
  });

  it("プレビューとほかの画面のメッセージでは変わらない", () => {
    const store = new VideoStore();
    const before = store.get();
    store.apply({ type: "video_preview", jpeg: "AAAA" });
    store.apply({ type: "meters", levels: {} });
    expect(store.get()).toBe(before);
  });
});
