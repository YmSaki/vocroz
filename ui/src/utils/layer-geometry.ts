// SPDX-License-Identifier: AGPL-3.0-only
// 映像のレイヤーの配置（位置、大きさ、切り抜き、不透明度）の計算。
// 位置と大きさはキャンバスの幅と高さを 1 とする相対値、切り抜きはソースの画の幅と高さを 1 とする相対値。
// 範囲の規則の正本はエンジン（modules/video の is_valid_geometry、docs/adr/0046-video-architecture.md）で、
// エンジンは規則に合わないドラッグを何も返さずに捨てる。ドラッグの値が捨てられて表示が戻らないよう、
// 送る前に同じ範囲へ収める。

/** レイヤーの配置。ui/src/ipc/messages.ts の VideoLayerGeometry と同じ形。 */
export interface LayerGeometryValue {
  x: number;
  y: number;
  width: number;
  height: number;
  crop_left: number;
  crop_top: number;
  crop_right: number;
  crop_bottom: number;
  opacity: number;
}

/** 位置と大きさの上限（キャンバスの相対値）。エンジンの kMaxLayerExtent と同じ値。 */
export const kMaxLayerExtent = 4;
/**
 * 大きさの下限（キャンバスの相対値）。エンジンは 0 より大きければ受け付けるが、ドラッグで 0 に潰して
 * つかめなくならないよう、キャンバスの 1% を下限にする。
 */
export const kMinLayerSize = 0.01;
/**
 * 向かい合う切り抜きの和の上限。エンジンは 1 未満を求めるので、見える部分が 1% は残るようにする。
 */
export const kMaxCropSum = 0.99;
/** 値を丸める桁。キャンバスの 1920 px でも 0.02 px の細かさで、送る JSON を短く保つ。 */
const kPrecision = 1e5;

/** キャンバス全体に置く、切り抜きなし、不透明の配置。新しいレイヤーの既定値。 */
export const kFullCanvasGeometry: Readonly<LayerGeometryValue> = {
  x: 0,
  y: 0,
  width: 1,
  height: 1,
  crop_left: 0,
  crop_top: 0,
  crop_right: 0,
  crop_bottom: 0,
  opacity: 1,
};

function clamp(value: number, min: number, max: number): number {
  if (!Number.isFinite(value)) return min;
  return Math.min(max, Math.max(min, value));
}

function round(value: number): number {
  return Math.round(value * kPrecision) / kPrecision;
}

/** 向かい合う切り抜きを、和が上限を超えないように収める。後から動かした側（second）を削る。 */
function clampCropPair(first: number, second: number): [number, number] {
  const a = clamp(first, 0, kMaxCropSum);
  const b = clamp(second, 0, kMaxCropSum - a);
  return [a, b];
}

/**
 * 配置をエンジンが受け付ける範囲に収め、丸める。
 * @param geometry 収める配置
 * @returns 範囲に収めた新しい配置
 */
export function clampGeometry(geometry: LayerGeometryValue): LayerGeometryValue {
  const [cropLeft, cropRight] = clampCropPair(geometry.crop_left, geometry.crop_right);
  const [cropTop, cropBottom] = clampCropPair(geometry.crop_top, geometry.crop_bottom);
  return {
    x: round(clamp(geometry.x, -kMaxLayerExtent, kMaxLayerExtent)),
    y: round(clamp(geometry.y, -kMaxLayerExtent, kMaxLayerExtent)),
    width: round(clamp(geometry.width, kMinLayerSize, kMaxLayerExtent)),
    height: round(clamp(geometry.height, kMinLayerSize, kMaxLayerExtent)),
    crop_left: round(cropLeft),
    crop_top: round(cropTop),
    crop_right: round(cropRight),
    crop_bottom: round(cropBottom),
    opacity: round(clamp(geometry.opacity, 0, 1)),
  };
}

/**
 * レイヤーを動かす。
 * @param start ドラッグを始めたときの配置
 * @param dx 横の移動量（キャンバスの幅を 1 とする相対値）
 * @param dy 縦の移動量（キャンバスの高さを 1 とする相対値）
 * @returns 範囲に収めた新しい配置
 */
export function moveGeometry(
  start: LayerGeometryValue,
  dx: number,
  dy: number,
): LayerGeometryValue {
  return clampGeometry({ ...start, x: start.x + dx, y: start.y + dy });
}

/**
 * 右下の角をつかんで大きさを変える。左上の角は動かさない。
 * @param start ドラッグを始めたときの配置
 * @param dw 幅の変化量（キャンバスの幅を 1 とする相対値）
 * @param dh 高さの変化量（キャンバスの高さを 1 とする相対値）
 * @returns 範囲に収めた新しい配置
 */
export function resizeGeometry(
  start: LayerGeometryValue,
  dw: number,
  dh: number,
): LayerGeometryValue {
  return clampGeometry({ ...start, width: start.width + dw, height: start.height + dh });
}
