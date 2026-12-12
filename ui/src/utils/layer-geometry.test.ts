// SPDX-License-Identifier: AGPL-3.0-only
// レイヤーの配置の計算。エンジンが捨てる値（範囲の外、大きさ 0、切り抜きの和が 1 以上）を送らない。
import { describe, expect, it } from "vitest";
import {
  clampGeometry,
  kFullCanvasGeometry,
  kMaxCropSum,
  kMaxLayerExtent,
  kMinLayerSize,
  moveGeometry,
  resizeGeometry,
} from "./layer-geometry";

describe("clampGeometry", () => {
  it("範囲の中の値はそのまま返す", () => {
    const g = { ...kFullCanvasGeometry, x: 0.25, y: -0.5, width: 0.5, opacity: 0.4 };
    expect(clampGeometry(g)).toEqual(g);
  });

  it("位置と大きさをキャンバスの 4 倍までに、大きさの下限を 1% に収める", () => {
    const g = clampGeometry({ ...kFullCanvasGeometry, x: 9, y: -9, width: 0, height: 99 });
    expect(g.x).toBe(kMaxLayerExtent);
    expect(g.y).toBe(-kMaxLayerExtent);
    expect(g.width).toBe(kMinLayerSize);
    expect(g.height).toBe(kMaxLayerExtent);
  });

  it("向かい合う切り抜きの和を 1 未満に収め、不透明度を 0〜1 に収める", () => {
    const g = clampGeometry({
      ...kFullCanvasGeometry,
      crop_left: 0.7,
      crop_right: 0.7,
      crop_top: -1,
      crop_bottom: 2,
      opacity: 1.5,
    });
    expect(g.crop_left + g.crop_right).toBeCloseTo(kMaxCropSum);
    expect(g.crop_left).toBe(0.7);
    expect(g.crop_top).toBe(0);
    expect(g.crop_bottom).toBe(kMaxCropSum);
    expect(g.opacity).toBe(1);
  });

  it("数でない値は下限にする", () => {
    expect(clampGeometry({ ...kFullCanvasGeometry, x: Number.NaN }).x).toBe(-kMaxLayerExtent);
  });
});

describe("ドラッグ", () => {
  it("動かしても大きさは変わらない", () => {
    const g = moveGeometry({ ...kFullCanvasGeometry, width: 0.5, height: 0.5 }, 0.1, 0.2);
    expect(g).toMatchObject({ x: 0.1, y: 0.2, width: 0.5, height: 0.5 });
  });

  it("右下の角で大きさを変え、左上は動かさない", () => {
    const g = resizeGeometry({ ...kFullCanvasGeometry, x: 0.2, y: 0.2 }, -0.6, -2);
    expect(g).toMatchObject({ x: 0.2, y: 0.2, width: 0.4, height: kMinLayerSize });
  });
});
