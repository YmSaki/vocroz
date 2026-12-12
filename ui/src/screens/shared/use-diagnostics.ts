// SPDX-License-Identifier: AGPL-3.0-only
// 診断レポートを作るコマンドを送るフック。親機と子機の両方の画面で使う。
// 表示は ACK のあとに届く diagnostics_updated で変わるので、ここでは ACK を待っていることだけを扱う。
// 作り終えたことは remote-pa の通知（notice）がトーストで知らせる（docs/adr/0061-diagnostic-report-from-ui.md）。

import { useState } from "preact/hooks";
import type { EngineClient } from "../../ipc/engine-client";
import type { DiagnosticsInfo } from "../../ipc/messages";
import type { DiagnosticsStore } from "../../state/diagnostics-store";
import type { ToastStore } from "../../state/toast-store";
import { useStore } from "../../state/use-store";
import { reportCommandResult } from "./feedback";

/** 診断レポートの表示と操作のハンドラー。 */
export interface DiagnosticsActions {
  /** 診断レポートの状態。まだ届いていなければ null。 */
  diagnostics: DiagnosticsInfo | null;
  /** コマンドの ACK を待っているか。 */
  pending: boolean;
  /** 診断レポートを作る。 */
  create: () => void;
}

/**
 * 診断レポートの表示と操作のハンドラーを返す。
 * @param client エンジンのクライアント
 * @param store 診断レポートの状態のストア
 * @param toasts 失敗を知らせるトーストのストア
 */
export function useDiagnostics(
  client: EngineClient,
  store: DiagnosticsStore,
  toasts: ToastStore,
): DiagnosticsActions {
  const diagnostics = useStore(store);
  const [pending, setPending] = useState(false);
  const create = (): void => {
    if (diagnostics === null || pending || diagnostics.state !== "IDLE") return;
    setPending(true);
    void client
      .sendCommand(diagnostics.entity_id, diagnostics.revision, {
        type: "create_diagnostic_report",
      })
      .then((result) => {
        setPending(false);
        reportCommandResult(result, toasts);
      });
  };
  return { diagnostics, pending, create };
}
