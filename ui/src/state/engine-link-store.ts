// SPDX-License-Identifier: AGPL-3.0-only
// UI ホストとエンジンの経路の状態を保持するストア。
// UI ホスト（親機モードの remote-pa）が engine_lost で経路を失ったことを知らせ、
// 次のスナップショットで再びつながったことが分かる。状態を導出せず、届いた知らせをそのまま保持する
// （docs/adr/0052-engine-lost-and-unclean-exit.md）。

import type { EngineToUiMessage } from "../ipc/messages";
import { Store } from "./store";

/** エンジンとの経路の状態。connecting は最初のスナップショットを待っている間、lost は経路を失った後。 */
export type EngineLinkState = "connecting" | "attached" | "lost";

/** エンジンとの経路の状態のストア。 */
export class EngineLinkStore extends Store<EngineLinkState> {
  constructor() {
    super("connecting");
  }

  /**
   * エンジンからのメッセージを取り込む。engine_lost とスナップショット以外は無視する。
   * @param message エンジン（か UI ホスト）からのメッセージ
   */
  apply(message: EngineToUiMessage): void {
    if (message.type === "engine_lost") this.set("lost");
    else if (message.type === "mixer_snapshot") this.set("attached");
  }
}
