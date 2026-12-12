// SPDX-License-Identifier: AGPL-3.0-only
// 編集中のシーンのレイヤー（Production Editor の区画）。名前、レイヤーの重なりの順（Z-order）と削除、
// 選んだレイヤーの配置（位置、大きさ、切り抜き、不透明度）の数値の欄を置く。
// 名前、順、削除は離散の操作で、ACK の後に届く状態で表示が変わる。配置の欄は台のドラッグと同じ連続値の
// 操作で、入力中は手元の値を表示する（楽観的更新）。

import { t, type MessageKey } from "../../i18n/i18n";
import type { VideoLayer, VideoLayerGeometry, VideoScene } from "../../ipc/messages";
import type { LayerDirection } from "./production-edit";

/** 数値の欄の 1 つ。値はパーセントで見せる（キャンバスかソースの画の幅と高さが 100%）。 */
interface GeometryField {
  key: keyof VideoLayerGeometry;
  label: MessageKey;
  min: number;
  max: number;
}

/** 欄の範囲（%）。エンジンの範囲に合わせ、細かな上限は送る前に収める（clampGeometry）。 */
const kGeometryFields: readonly GeometryField[] = [
  { key: "x", label: "production.geometry.x", min: -400, max: 400 },
  { key: "y", label: "production.geometry.y", min: -400, max: 400 },
  { key: "width", label: "production.geometry.width", min: 1, max: 400 },
  { key: "height", label: "production.geometry.height", min: 1, max: 400 },
  { key: "crop_left", label: "production.geometry.crop_left", min: 0, max: 99 },
  { key: "crop_top", label: "production.geometry.crop_top", min: 0, max: 99 },
  { key: "crop_right", label: "production.geometry.crop_right", min: 0, max: 99 },
  { key: "crop_bottom", label: "production.geometry.crop_bottom", min: 0, max: 99 },
];

/** パーセントの表示を 0.1% に丸める。 */
function toPercent(value: number): number {
  return Math.round(value * 1000) / 10;
}

/** レイヤーの区画の props。 */
export interface LayerPanelProps {
  scene: VideoScene;
  /** 手前から奥の順に並べる前の、奥から手前の順のレイヤー（シーンの設定のまま）。 */
  layers: readonly VideoLayer[];
  selectedLayerId: string | null;
  labelOf: (layer: VideoLayer) => string;
  /** 表示する配置（操作中は手元の値）。 */
  geometryOf: (layer: VideoLayer) => VideoLayerGeometry;
  /** シーンへのコマンドの応答を待っている。 */
  pending: boolean;
  onSelect: (layerId: string) => void;
  onRename: (name: string) => void;
  onMove: (layerId: string, direction: LayerDirection) => void;
  onRemove: (layerId: string) => void;
  onGeometryInput: (layerId: string, geometry: VideoLayerGeometry) => void;
  onGeometryCommit: (layerId: string, geometry: VideoLayerGeometry) => void;
}

/** 編集中のシーンのレイヤーの区画。 */
export function LayerPanel({
  scene,
  layers,
  selectedLayerId,
  labelOf,
  geometryOf,
  pending,
  onSelect,
  onRename,
  onMove,
  onRemove,
  onGeometryInput,
  onGeometryCommit,
}: LayerPanelProps) {
  const selected = layers.find((l) => l.layer_id === selectedLayerId);
  // 一覧は手前のレイヤーを上に並べる（重なりの見た目と同じ向き）。
  const frontFirst = [...layers].reverse();
  return (
    <section class="production-panel layer-panel" aria-label={t("production.layers")}>
      <label class="production-field">
        <span>{t("production.scene_name")}</span>
        <input
          // 名前は確定（Enter かフォーカスを外す）で送る。ACK の後の名前で欄を作り直す。
          key={`${scene.entity_id}-${scene.revision}`}
          type="text"
          defaultValue={scene.config.name}
          disabled={pending}
          onChange={(e) => {
            const name = e.currentTarget.value.trim();
            if (name !== scene.config.name) onRename(name);
          }}
        />
      </label>
      <h2>{t("production.layers")}</h2>
      {layers.length === 0 ? (
        <p class="production-empty">{t("production.no_layers")}</p>
      ) : (
        <ol class="production-list">
          {frontFirst.map((layer) => {
            const name = labelOf(layer);
            const index = layers.indexOf(layer);
            return (
              <li
                key={layer.layer_id}
                class={`production-list__item${layer.layer_id === selectedLayerId ? " production-list__item--editing" : ""}`}
              >
                <button
                  type="button"
                  class="production-list__select"
                  aria-pressed={layer.layer_id === selectedLayerId}
                  aria-label={t("production.layer_select_named", { name })}
                  onClick={() => onSelect(layer.layer_id)}
                >
                  {name}
                </button>
                <div class="production-list__actions">
                  <button
                    type="button"
                    disabled={pending || index === layers.length - 1}
                    aria-label={t("production.layer_front_named", { name })}
                    onClick={() => onMove(layer.layer_id, "front")}
                  >
                    {t("production.layer_front")}
                  </button>
                  <button
                    type="button"
                    disabled={pending || index === 0}
                    aria-label={t("production.layer_back_named", { name })}
                    onClick={() => onMove(layer.layer_id, "back")}
                  >
                    {t("production.layer_back")}
                  </button>
                  <button
                    type="button"
                    disabled={pending}
                    aria-label={t("production.layer_remove_named", { name })}
                    onClick={() => onRemove(layer.layer_id)}
                  >
                    {t("production.remove")}
                  </button>
                </div>
              </li>
            );
          })}
        </ol>
      )}
      {selected !== undefined && (
        <GeometryEditor
          name={labelOf(selected)}
          geometry={geometryOf(selected)}
          onInput={(g) => onGeometryInput(selected.layer_id, g)}
          onCommit={(g) => onGeometryCommit(selected.layer_id, g)}
        />
      )}
    </section>
  );
}

interface GeometryEditorProps {
  name: string;
  geometry: VideoLayerGeometry;
  onInput: (geometry: VideoLayerGeometry) => void;
  onCommit: (geometry: VideoLayerGeometry) => void;
}

/** 選んだレイヤーの配置の数値の欄。 */
function GeometryEditor({ name, geometry, onInput, onCommit }: GeometryEditorProps) {
  const read = (key: keyof VideoLayerGeometry, raw: string): VideoLayerGeometry | undefined => {
    const value = Number(raw);
    if (raw === "" || !Number.isFinite(value)) return undefined;
    return { ...geometry, [key]: value / 100 };
  };
  return (
    <fieldset class="geometry-editor">
      <legend>{t("production.geometry_of", { name })}</legend>
      {kGeometryFields.map((field) => (
        <label key={field.key} class="production-field geometry-editor__field">
          <span>{t(field.label)}</span>
          <input
            type="number"
            step={0.1}
            min={field.min}
            max={field.max}
            value={toPercent(geometry[field.key])}
            onInput={(e) => {
              const next = read(field.key, e.currentTarget.value);
              if (next !== undefined) onInput(next);
            }}
            onChange={(e) => {
              const next = read(field.key, e.currentTarget.value);
              if (next !== undefined) onCommit(next);
            }}
          />
        </label>
      ))}
      <label class="production-field geometry-editor__field">
        <span>{t("production.geometry.opacity")}</span>
        <input
          type="range"
          min={0}
          max={100}
          step={1}
          value={toPercent(geometry.opacity)}
          onInput={(e) => {
            const next = read("opacity", e.currentTarget.value);
            if (next !== undefined) onInput(next);
          }}
          onChange={(e) => {
            const next = read("opacity", e.currentTarget.value);
            if (next !== undefined) onCommit(next);
          }}
        />
        <output>{`${toPercent(geometry.opacity)}%`}</output>
      </label>
    </fieldset>
  );
}
