// SPDX-License-Identifier: AGPL-3.0-only
// 更新の確認と適用のコマンドを送るフック。親機と子機の両方の画面で使う。
// 表示は ACK のあとに届く update_updated で変わるので、ここでは ACK を待っていることだけを扱う。
// セッション中の適用は remote-pa が INVALID_STATE で拒否するので、その理由をトーストで伝える。

import { useState } from "preact/hooks";
import { t } from "../../i18n/i18n";
import type { EngineClient } from "../../ipc/engine-client";
import type { UpdateInfo } from "../../ipc/messages";
import type { ToastStore } from "../../state/toast-store";
import type { UpdateStore } from "../../state/update-store";
import { useStore } from "../../state/use-store";
import { reportCommandResult } from "./feedback";

/** 更新の表示と操作のハンドラー。 */
export interface UpdateActions {
  /** 更新の状態。まだ届いていなければ null。 */
  update: UpdateInfo | null;
  /** 更新のコマンドの ACK を待っているか。 */
  pending: boolean;
  /** 更新を確認する。 */
  check: () => void;
  /** 確認済みの更新を適用して再起動する。 */
  apply: () => void;
}

/**
 * 更新の表示と操作のハンドラーを返す。
 * @param client エンジンのクライアント
 * @param updates 更新の状態のストア
 * @param toasts 失敗を知らせるトーストのストア
 */
export function useUpdate(
  client: EngineClient,
  updates: UpdateStore,
  toasts: ToastStore,
): UpdateActions {
  const update = useStore(updates);
  const [pending, setPending] = useState(false);
  const send = (type: "check_update" | "apply_update"): void => {
    if (update === null || pending) return;
    setPending(true);
    void client.sendCommand(update.entity_id, update.revision, { type }).then((result) => {
      setPending(false);
      if (!result.ok && type === "apply_update" && result.error_code === "INVALID_STATE") {
        toasts.push(
          "info",
          t("toast.update_after_session", { version: update.available_version ?? "" }),
        );
        return;
      }
      reportCommandResult(result, toasts);
    });
  };
  return { update, pending, check: () => send("check_update"), apply: () => send("apply_update") };
}
