// SPDX-License-Identifier: AGPL-3.0-only
// Production Editor の編集の組み立て。送る設定を今の設定から作り、エンジンが拒否する入力を送らない。
import { describe, expect, it } from "vitest";
import type { VideoSceneConfig } from "../../ipc/messages";
import { kFullCanvasGeometry } from "../../utils/layer-geometry";
import {
  addLayer,
  emptySourceConfig,
  isSourceConfigComplete,
  moveLayer,
  newVideoId,
  normalizeSourceConfig,
  removeLayer,
} from "./production-edit";

const scene: VideoSceneConfig = {
  name: "メイン",
  layers: [
    { layer_id: "layer-a", source_id: "src-1", geometry: kFullCanvasGeometry },
    { layer_id: "layer-b", source_id: "src-2", geometry: kFullCanvasGeometry },
  ],
};

describe("ID", () => {
  it("接頭辞を付け、エンジンの ID の上限（64 バイト）に収め、毎回違う値にする", () => {
    const a = newVideoId("layer-");
    const b = newVideoId("layer-");
    expect(a.startsWith("layer-")).toBe(true);
    expect(a.length).toBeLessThanOrEqual(64);
    expect(a).not.toBe(b);
  });
});

describe("レイヤーの編集", () => {
  it("新しいレイヤーはいちばん手前に、キャンバス全体の大きさで足す", () => {
    const next = addLayer(scene, "layer-c", "src-3");
    expect(next.layers.map((l) => l.layer_id)).toEqual(["layer-a", "layer-b", "layer-c"]);
    expect(next.layers[2]?.geometry).toEqual(kFullCanvasGeometry);
    // 元の設定は変えない（表示は ACK の後に届く状態で変わる）。
    expect(scene.layers).toHaveLength(2);
  });

  it("レイヤーを取り除く", () => {
    expect(removeLayer(scene, "layer-a").layers.map((l) => l.layer_id)).toEqual(["layer-b"]);
  });

  it("Z-order を 1 つずつ動かし、端のレイヤーはそれ以上動かさない", () => {
    expect(moveLayer(scene, "layer-a", "front")?.layers.map((l) => l.layer_id)).toEqual([
      "layer-b",
      "layer-a",
    ]);
    expect(moveLayer(scene, "layer-b", "back")?.layers.map((l) => l.layer_id)).toEqual([
      "layer-b",
      "layer-a",
    ]);
    expect(moveLayer(scene, "layer-b", "front")).toBeUndefined();
    expect(moveLayer(scene, "layer-a", "back")).toBeUndefined();
    expect(moveLayer(scene, "layer-x", "front")).toBeUndefined();
  });
});

describe("ソースの設定", () => {
  it("種類で使わない欄を空にして送る", () => {
    const config = normalizeSourceConfig({
      ...emptySourceConfig("DISPLAY"),
      name: " 画面 ",
      path: "logo.png",
      display_device: "\\\\.\\DISPLAY1",
      capture_cursor: true,
    });
    expect(config).toEqual({
      ...emptySourceConfig("DISPLAY"),
      name: "画面",
      display_device: "\\\\.\\DISPLAY1",
      capture_cursor: true,
    });
    // 静止画にはカーソルがない。
    const still = normalizeSourceConfig({
      ...emptySourceConfig("STILL_IMAGE"),
      path: "logo.png",
      capture_cursor: true,
    });
    expect(still.capture_cursor).toBe(false);
  });

  it("種類に必要な欄がそろっていなければ送らない", () => {
    expect(isSourceConfigComplete(emptySourceConfig("STILL_IMAGE"))).toBe(false);
    expect(
      isSourceConfigComplete({ ...emptySourceConfig("WINDOW"), window_executable: "obs64.exe" }),
    ).toBe(false);
    expect(
      isSourceConfigComplete({
        ...emptySourceConfig("WINDOW"),
        window_executable: "obs64.exe",
        window_title: "OBS",
      }),
    ).toBe(true);
    expect(isSourceConfigComplete({ ...emptySourceConfig("DISPLAY"), display_device: "D1" })).toBe(
      true,
    );
  });
});
