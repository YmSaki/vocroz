// SPDX-License-Identifier: AGPL-3.0-only
// レイヤーの配置のドラッグの結果を、楽観的な表示とトーストにつなぐ（connectContinuousFeedback の映像版）。

import { t } from "../../i18n/i18n";
import type { EngineClient } from "../../ipc/engine-client";
import type { VideoLayerGeometry } from "../../ipc/messages";
import type { OptimisticStore } from "../../state/optimistic-store";
import type { ToastStore } from "../../state/toast-store";

/**
 * ドラッグの ACK がそろったら楽観的な表示を外し、期限内に来なければ表示を戻して警告を出す。
 * @param client エンジンのクライアント
 * @param drags レイヤーの配置の楽観的更新のストア
 * @param toasts トーストのストア
 * @returns つなぎを外す関数
 */
export function connectLayerGeometryFeedback(
  client: EngineClient,
  drags: OptimisticStore<VideoLayerGeometry>,
  toasts: ToastStore,
): () => void {
  return client.onLayerGeometryOutcome((layerId, outcome) => {
    switch (outcome) {
      case "settled":
        drags.settle(layerId);
        return;
      case "timeout":
        drags.revert(layerId);
        toasts.push("warning", t("toast.layer_not_applied"));
        return;
    }
  });
}
