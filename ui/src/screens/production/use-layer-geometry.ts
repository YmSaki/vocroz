// SPDX-License-Identifier: AGPL-3.0-only
// レイヤーの配置のドラッグを、楽観的更新と間引き送信につなぐフック（use-continuous-gain の映像版）。
//
// ドラッグ中は手元の配置を表示し、エンジンへは 60 Hz に間引いて set_video_layer_geometry で送る。
// 操作が終わったら残りを送り、ACK（video_layer_geometry_ack）がそろった時点でエンジンの値の表示に戻す。
// ACK が来なかったときの戻しと警告は connectLayerGeometryFeedback が行う。
// 送る前に、エンジンが受け付ける範囲へ収める（範囲の外の値は何も返さずに捨てられ、表示が戻るため）。

import type { EngineClient } from "../../ipc/engine-client";
import type { VideoLayerGeometry } from "../../ipc/messages";
import type { OptimisticStore } from "../../state/optimistic-store";
import { useStore } from "../../state/use-store";
import { clampGeometry } from "../../utils/layer-geometry";

/** レイヤーの配置の操作のハンドラー。 */
export interface LayerGeometryControl {
  /** 表示する配置。操作中は手元の値、それ以外はエンジンの値。 */
  displayValue: (layerId: string, engineValue: VideoLayerGeometry) => VideoLayerGeometry;
  /** 操作中の配置の変化。 */
  onInput: (layerId: string, value: VideoLayerGeometry) => void;
  /** 操作の確定。 */
  onCommit: (layerId: string, value: VideoLayerGeometry) => void;
}

/**
 * レイヤーの配置の操作のハンドラーを返す。
 * @param client エンジンのクライアント
 * @param drags レイヤーの配置の楽観的更新のストア
 */
export function useLayerGeometry(
  client: EngineClient,
  drags: OptimisticStore<VideoLayerGeometry>,
): LayerGeometryControl {
  const overlay = useStore(drags);
  return {
    displayValue: (layerId, engineValue) => overlay.get(layerId)?.value ?? engineValue,
    onInput: (layerId, value) => {
      const clamped = clampGeometry(value);
      drags.begin(layerId, clamped);
      client.setLayerGeometry(layerId, clamped);
    },
    onCommit: (layerId, value) => {
      const clamped = clampGeometry(value);
      drags.begin(layerId, clamped);
      client.setLayerGeometry(layerId, clamped);
      client.flush(layerId);
      drags.release(layerId);
    },
  };
}
