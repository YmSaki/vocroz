// SPDX-License-Identifier: AGPL-3.0-only
// 親機モードの状態を保持するストア。
// エンジンから届いたスナップショットと差分イベントをそのまま保持するだけで、状態を導出しない
// （エンジン主権。AGENTS.md 第 12 節）。

import type { EngineToUiMessage, MixerSnapshot } from "../ipc/messages";
import { Store } from "./store";

/** 親機モードの状態。スナップショットが届くまでは null。 */
export type MixerState = MixerSnapshot | null;

/** 親機モードの状態のストア。 */
export class MixerStore extends Store<MixerState> {
  constructor() {
    super(null);
  }

  /**
   * エンジンからのメッセージを取り込む。親機モードに関係しないメッセージは無視する。
   * @param message エンジンからのメッセージ
   */
  apply(message: EngineToUiMessage): void {
    if (message.type === "mixer_snapshot") {
      this.set(message.snapshot);
      return;
    }
    if (message.type === "engine_lost") {
      // エンジンが止まったので、表示している状態はもう正ではない。古い値を出し続けて操作させない
      // よう捨て、次のスナップショットを待つ（docs/adr/0052-engine-lost-and-unclean-exit.md）。
      this.set(null);
      return;
    }
    const current = this.get();
    // スナップショットより前に届いた差分は、適用先がないので捨てる（直後のスナップショットに含まれる）。
    if (current === null) return;
    switch (message.type) {
      case "session_updated":
        this.set({ ...current, session: message.session });
        return;
      case "channel_updated": {
        const index = current.channels.findIndex((c) => c.entity_id === message.channel.entity_id);
        // 新しいストリップは末尾に足す。既存のストリップの位置は変えない（本番中に並びを変えないため）。
        const channels =
          index < 0
            ? [...current.channels, message.channel]
            : current.channels.map((c, i) => (i === index ? message.channel : c));
        this.set({ ...current, channels });
        return;
      }
      case "channel_removed":
        this.set({
          ...current,
          channels: current.channels.filter((c) => c.entity_id !== message.entity_id),
        });
        return;
      case "master_updated":
        this.set({ ...current, master: message.master });
        return;
      case "pending_updated":
        this.set({ ...current, pending: message.pending });
        return;
      case "routing_updated":
        this.set({ ...current, routing: message.routing });
        return;
      case "route_level_updated": {
        const levels = current.routing.levels.map((l) =>
          l.entity_id === message.level.entity_id ? message.level : l,
        );
        this.set({ ...current, routing: { ...current.routing, levels } });
        return;
      }
      case "external_output_updated":
        this.set({ ...current, external_output: message.external_output });
        return;
      case "recorder_updated":
        this.set({ ...current, recorder: message.recorder });
        return;
      case "media_player_updated":
        this.set({ ...current, media_player: message.media_player });
        return;
      case "media_library_updated":
        this.set({ ...current, media_library: message.files });
        return;
      case "client_snapshot":
      case "client_updated":
      case "ack":
      case "reject":
      case "gain_ack":
      case "meters":
      case "link_stats":
      case "notice":
      case "invite_received":
      // 映像の状態は映像の画面のストア（VideoStore）が保持する（docs/adr/0046-video-architecture.md）。
      case "video_updated":
      case "video_source_updated":
      case "video_source_removed":
      case "video_scene_updated":
      case "video_scene_removed":
      case "video_layer_geometry_ack":
      case "video_process_updated":
      case "video_recorder_updated":
      case "video_output_updated":
      // プレビューは高頻度の観測値で、ストアには置かず画面が直接 Canvas に描く（V6）。
      case "video_preview":
      case "update_updated":
      case "diagnostics_updated":
        return;
    }
  }
}
