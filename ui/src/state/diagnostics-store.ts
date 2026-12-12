// SPDX-License-Identifier: AGPL-3.0-only
// 診断レポートの作成の状態（diagnostics_updated）を保持するストア。
// 正本は remote-pa（DiagnosticsGate）が持ち、親機モードと子機モードの両方で同じメッセージが届く
// （docs/adr/0061-diagnostic-report-from-ui.md）。スナップショットとは別に届くので、画面ごとのストアとは分ける。

import type { DiagnosticsInfo, EngineToUiMessage } from "../ipc/messages";
import { Store } from "./store";

/** 診断レポートの状態。まだ届いていなければ null。 */
export type DiagnosticsViewState = DiagnosticsInfo | null;

/** 診断レポートの状態のストア。 */
export class DiagnosticsStore extends Store<DiagnosticsViewState> {
  constructor() {
    super(null);
  }

  /**
   * エンジンからのメッセージを取り込む。diagnostics_updated 以外は無視する。
   * @param message エンジンからのメッセージ
   */
  apply(message: EngineToUiMessage): void {
    if (message.type !== "diagnostics_updated") return;
    this.set(message.diagnostics);
  }
}
