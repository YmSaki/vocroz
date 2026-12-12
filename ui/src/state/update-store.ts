// SPDX-License-Identifier: AGPL-3.0-only
// 更新の確認と適用の状態（update_updated）を保持するストア。
// 正本は remote-pa（UpdateGate）が持ち、親機モードと子機モードの両方で同じメッセージが届く
// （docs/adr/0013-installer-and-updater.md）。スナップショットとは別に届くので、画面ごとのストアとは分ける。

import type { EngineToUiMessage, UpdateInfo } from "../ipc/messages";
import { Store } from "./store";

/** 更新の状態。まだ届いていなければ null。 */
export type UpdateViewState = UpdateInfo | null;

/** 更新の状態のストア。 */
export class UpdateStore extends Store<UpdateViewState> {
  constructor() {
    super(null);
  }

  /**
   * エンジンからのメッセージを取り込む。update_updated 以外は無視する。
   * @param message エンジンからのメッセージ
   */
  apply(message: EngineToUiMessage): void {
    if (message.type !== "update_updated") return;
    this.set(message.update);
  }
}
