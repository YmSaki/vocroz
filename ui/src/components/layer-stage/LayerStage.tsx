// SPDX-License-Identifier: AGPL-3.0-only
// 映像のシーンのレイヤーを、キャンバスの縮図の上に並べて動かす台（Presentational Component）。
// レイヤーの枠をドラッグして動かし、右下の角をドラッグして大きさを変える。選んだ枠は矢印キーでも動かせる
// （Shift で大きく動かす）。値は onChange（操作中）と onCommit（操作の終わり）で知らせるだけで、
// 送るのは呼び出し側（連続値のコマンド。docs/adr/0046-video-architecture.md）。
// 位置と大きさはキャンバスの相対値（0〜1 が画面の中）で、範囲は utils/layer-geometry で収める。

import type { JSX } from "preact";
import { useRef } from "preact/hooks";
import { t } from "../../i18n/i18n";
import { moveGeometry, resizeGeometry, type LayerGeometryValue } from "../../utils/layer-geometry";
import "./LayerStage.css";

/** 台に並べるレイヤー 1 つ。 */
export interface StageLayer {
  id: string;
  /** 表示名（ソースの名前）。 */
  label: string;
  geometry: LayerGeometryValue;
  /** ソースが映っていない（見失った、取り込めない）。枠を目立たせて知らせる。 */
  warning?: boolean;
}

/** レイヤーの台の props。 */
export interface LayerStageProps {
  /** キャンバスの縦横比（幅 / 高さ）。 */
  aspect: number;
  /** 奥から手前の順のレイヤー。 */
  layers: readonly StageLayer[];
  selectedId: string | null;
  /** 台の読み上げ名。 */
  label: string;
  /** 操作できないとき（エンジンの応答待ちなど）。 */
  disabled?: boolean;
  onSelect: (layerId: string) => void;
  /** 操作中の配置。 */
  onChange: (layerId: string, geometry: LayerGeometryValue) => void;
  /** 操作の終わりの配置。 */
  onCommit: (layerId: string, geometry: LayerGeometryValue) => void;
}

/** 矢印キー 1 回の移動量（キャンバスの相対値）。 */
const kKeyStep = 0.01;
/** Shift を押しながらの移動量。 */
const kKeyStepLarge = 0.1;

/** ドラッグ中の状態。描画に使わないので ref に持つ。 */
interface Drag {
  layerId: string;
  mode: "move" | "resize";
  pointerId: number;
  startX: number;
  startY: number;
  /** 台の大きさ（px）。移動量をキャンバスの相対値にする。 */
  width: number;
  height: number;
  start: LayerGeometryValue;
  last: LayerGeometryValue | undefined;
}

function percent(value: number): string {
  return `${value * 100}%`;
}

/** レイヤーの台。 */
export function LayerStage({
  aspect,
  layers,
  selectedId,
  label,
  disabled = false,
  onSelect,
  onChange,
  onCommit,
}: LayerStageProps) {
  const stageRef = useRef<HTMLDivElement>(null);
  const drag = useRef<Drag | null>(null);

  const begin = (
    event: JSX.TargetedPointerEvent<HTMLElement>,
    layer: StageLayer,
    mode: Drag["mode"],
  ) => {
    if (disabled || event.button !== 0) return;
    event.stopPropagation();
    onSelect(layer.id);
    const rect = stageRef.current?.getBoundingClientRect();
    event.currentTarget.setPointerCapture?.(event.pointerId);
    drag.current = {
      layerId: layer.id,
      mode,
      pointerId: event.pointerId,
      startX: event.clientX,
      startY: event.clientY,
      // 大きさがわからない（描画前）ときは 1 px として扱い、0 で割らない。
      width: Math.max(1, rect?.width ?? 1),
      height: Math.max(1, rect?.height ?? 1),
      start: layer.geometry,
      last: undefined,
    };
  };

  const move = (event: JSX.TargetedPointerEvent<HTMLElement>) => {
    const current = drag.current;
    if (current === null || current.pointerId !== event.pointerId) return;
    const dx = (event.clientX - current.startX) / current.width;
    const dy = (event.clientY - current.startY) / current.height;
    const next =
      current.mode === "move"
        ? moveGeometry(current.start, dx, dy)
        : resizeGeometry(current.start, dx, dy);
    current.last = next;
    onChange(current.layerId, next);
  };

  const end = (event: JSX.TargetedPointerEvent<HTMLElement>) => {
    const current = drag.current;
    if (current === null || current.pointerId !== event.pointerId) return;
    drag.current = null;
    // つかんだだけで動かさなかったときは、選ぶだけにして何も送らない。
    if (current.last !== undefined) onCommit(current.layerId, current.last);
  };

  const onKeyDown = (event: JSX.TargetedKeyboardEvent<HTMLElement>, layer: StageLayer) => {
    if (disabled) return;
    const step = event.shiftKey ? kKeyStepLarge : kKeyStep;
    const delta: Record<string, [number, number]> = {
      ArrowLeft: [-step, 0],
      ArrowRight: [step, 0],
      ArrowUp: [0, -step],
      ArrowDown: [0, step],
    };
    const d = delta[event.key];
    if (d === undefined) return;
    event.preventDefault();
    const next = moveGeometry(layer.geometry, d[0], d[1]);
    onChange(layer.id, next);
    onCommit(layer.id, next);
  };

  return (
    <div
      ref={stageRef}
      class="layer-stage"
      role="group"
      aria-label={label}
      style={{ aspectRatio: String(aspect) }}
    >
      {layers.map((layer, index) => {
        const g = layer.geometry;
        const selected = layer.id === selectedId;
        const classes = ["layer-stage__layer"];
        if (selected) classes.push("layer-stage__layer--selected");
        if (layer.warning === true) classes.push("layer-stage__layer--warning");
        return (
          <div
            key={layer.id}
            class={classes.join(" ")}
            role="button"
            tabIndex={0}
            aria-pressed={selected}
            aria-label={t("production.layer_box", { name: layer.label })}
            aria-disabled={disabled}
            data-layer-id={layer.id}
            style={{
              left: percent(g.x),
              top: percent(g.y),
              width: percent(g.width),
              height: percent(g.height),
              zIndex: index + 1,
              // 不透明度は枠の中の塗りに映し、枠と名前は見えるように残す。
              ["--layer-opacity" as string]: String(g.opacity),
            }}
            onPointerDown={(e) => begin(e, layer, "move")}
            onPointerMove={move}
            onPointerUp={end}
            onPointerCancel={end}
            onKeyDown={(e) => onKeyDown(e, layer)}
            onClick={() => onSelect(layer.id)}
          >
            <span class="layer-stage__label">{layer.label}</span>
            <span
              class="layer-stage__handle"
              aria-label={t("production.layer_resize", { name: layer.label })}
              onPointerDown={(e) => begin(e, layer, "resize")}
              onPointerMove={move}
              onPointerUp={end}
              onPointerCancel={end}
            />
          </div>
        );
      })}
    </div>
  );
}
