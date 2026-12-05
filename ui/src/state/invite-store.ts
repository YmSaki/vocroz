// SPDX-License-Identifier: AGPL-3.0-only
// 2 つ目の起動から渡された招待（invite_received）を保持するストア。
// 同じ招待が続けて渡されても入力欄に入れ直せるよう、受け取るたびに番号を進める。
// 招待はエンジンの状態ではなく入力欄の初期値なので、子機のストア（client-store.ts）とは分ける。

import type { EngineToUiMessage } from "../ipc/messages";
import { Store } from "./store";

/** 最後に渡された招待。まだ渡されていなければ null。 */
export type ReceivedInvite = Readonly<{ invite: string; serial: number }> | null;

/** 渡された招待のストア。 */
export class InviteStore extends Store<ReceivedInvite> {
  private serial = 0;

  constructor() {
    super(null);
  }

  /**
   * エンジンからのメッセージを取り込む。invite_received 以外は無視する。
   * @param message エンジンからのメッセージ
   */
  apply(message: EngineToUiMessage): void {
    if (message.type !== "invite_received") return;
    this.serial += 1;
    this.set({ invite: message.invite, serial: this.serial });
  }
}
