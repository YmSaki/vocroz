// SPDX-License-Identifier: AGPL-3.0-only
// Production Editor の編集の組み立て（純粋関数）。
// シーンの離散の編集（レイヤーの追加、削除、Z-order、名前）は、シーンの設定を丸ごと置き換えるコマンド
// （set_video_scene）で送るので、今の設定から送る設定を作る。結果はエンジンの ACK の後に届く状態で
// 表示する（エンジン主権）。規則の正本はエンジン（modules/video、docs/adr/0046-video-architecture.md）で、
// ここでは送る前に分かる誤り（入力の欠け）だけを見て、ボタンを押せないようにする。

import { newInstanceId } from "../../ipc/engine-client";
import type { VideoSceneConfig, VideoSourceConfig, VideoSourceKind } from "../../ipc/messages";
import { kFullCanvasGeometry } from "../../utils/layer-geometry";

/** 1 つのシーンのレイヤーの数の上限。エンジンの kMaxVideoLayersPerScene と同じ値。 */
export const kMaxLayersPerScene = 16;
/** ソースの数の上限。エンジンの kMaxVideoSources と同じ値。 */
export const kMaxSources = 32;
/** シーンの数の上限。エンジンの kMaxVideoScenes と同じ値。 */
export const kMaxScenes = 32;

/** UI が振る ID の接頭辞。エンジンが振る ID と重ならないよう、種類ごとに決まっている。 */
export type VideoIdPrefix = "src-" | "scene-" | "layer-";

/**
 * 新しいソース、シーン、レイヤーの ID を振る。レイヤーの ID はすべてのシーンを通して一意でなければ
 * ならないので、ほかの窓や前の画面と重ならないよう乱数で作る。
 * @param prefix 種類の接頭辞
 */
export function newVideoId(prefix: VideoIdPrefix): string {
  return `${prefix}${newInstanceId()}`;
}

/** レイヤーの Z-order を動かす向き。front は手前（配列の後ろ）、back は奥（配列の前）。 */
export type LayerDirection = "front" | "back";

/**
 * ソースを描くレイヤーを、いちばん手前に、キャンバス全体の大きさで足す。
 * @param config 今のシーンの設定
 * @param layerId 新しいレイヤーの ID
 * @param sourceId 描くソース
 */
export function addLayer(
  config: VideoSceneConfig,
  layerId: string,
  sourceId: string,
): VideoSceneConfig {
  return {
    ...config,
    layers: [
      ...config.layers,
      { layer_id: layerId, source_id: sourceId, geometry: { ...kFullCanvasGeometry } },
    ],
  };
}

/**
 * レイヤーを取り除く。
 * @param config 今のシーンの設定
 * @param layerId 取り除くレイヤー
 */
export function removeLayer(config: VideoSceneConfig, layerId: string): VideoSceneConfig {
  return { ...config, layers: config.layers.filter((l) => l.layer_id !== layerId) };
}

/**
 * レイヤーを 1 つ手前か奥へ動かす。端のレイヤーは動かせないので undefined を返す。
 * @param config 今のシーンの設定
 * @param layerId 動かすレイヤー
 * @param direction 向き
 */
export function moveLayer(
  config: VideoSceneConfig,
  layerId: string,
  direction: LayerDirection,
): VideoSceneConfig | undefined {
  const index = config.layers.findIndex((l) => l.layer_id === layerId);
  const target = direction === "front" ? index + 1 : index - 1;
  if (index < 0 || target < 0 || target >= config.layers.length) return undefined;
  const layers = [...config.layers];
  const moved = layers[index];
  const other = layers[target];
  if (moved === undefined || other === undefined) return undefined;
  layers[target] = moved;
  layers[index] = other;
  return { ...config, layers };
}

/**
 * 種類ごとの空のソースの設定。
 * @param kind ソースの種類
 */
export function emptySourceConfig(kind: VideoSourceKind): VideoSourceConfig {
  return {
    name: "",
    kind,
    path: "",
    window_executable: "",
    window_title: "",
    display_device: "",
    capture_cursor: false,
  };
}

/**
 * 送るソースの設定にする。種類で使わない欄を空にし、前後の空白を取る。エンジンは使わない欄に値があると
 * 拒否するので、種類を切り替えた後の入力の残りを送らない。
 * @param config 入力中の設定
 */
export function normalizeSourceConfig(config: VideoSourceConfig): VideoSourceConfig {
  const base = { ...emptySourceConfig(config.kind), name: config.name.trim() };
  switch (config.kind) {
    case "STILL_IMAGE":
      return { ...base, path: config.path.trim() };
    case "WINDOW":
      return {
        ...base,
        window_executable: config.window_executable.trim(),
        window_title: config.window_title.trim(),
        capture_cursor: config.capture_cursor,
      };
    case "DISPLAY":
      return {
        ...base,
        display_device: config.display_device.trim(),
        capture_cursor: config.capture_cursor,
      };
  }
}

/**
 * 種類に必要な欄がそろっているか。そろっていなければ送らない。
 * @param config 送る設定（normalizeSourceConfig の後）
 */
export function isSourceConfigComplete(config: VideoSourceConfig): boolean {
  switch (config.kind) {
    case "STILL_IMAGE":
      return config.path !== "";
    case "WINDOW":
      // タイトルのない窓は取り込めない（一覧に載せない）ので、タイトルも必須にする。
      return config.window_executable !== "" && config.window_title !== "";
    case "DISPLAY":
      return config.display_device !== "";
  }
}
